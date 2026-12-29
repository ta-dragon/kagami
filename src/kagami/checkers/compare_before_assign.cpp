// src/kagami/checkers/compare_before_assign.cpp — KGM-NUL-005 implementation.

#include "checkers/compare_before_assign.h"

#include "checkers/path_values.h"

namespace kagami::checkers {

CompareBeforeAssignChecker::CompareBeforeAssignChecker()
    : PathChecker("KGM-NUL-005", "COMPARE_BEFORE_ASSIGN", "null", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

namespace {

using K = ir::Node::Kind;

const ir::Node* bare(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
    n = n->kids.front();
  return n;
}

bool isPointerRef(const ir::Node* n, const ir::Node* read) {
  return n == read && (!n->type || n->type->isPointer);
}

/// `read` is what `condition` compares with null.
bool comparesWithNull(const ir::Node* condition, const ir::Node* read) {
  const ir::Node* n = bare(condition);
  if (!n)
    return false;
  if (isPointerRef(n, read))
    return true;
  if (n->kind == K::Unary && n->opSpelling == "!" && !n->kids.empty())
    return isPointerRef(bare(n->kids.front()), read);
  if (n->kind != K::Binary || n->kids.size() != 2)
    return false;
  if (n->opSpelling == "&&" || n->opSpelling == "||")
    return comparesWithNull(n->kids[0], read) || comparesWithNull(n->kids[1], read);
  if (n->opSpelling != "==" && n->opSpelling != "!=")
    return false;
  return (bare(n->kids[0]) == read && ir::isNullConstant(n->kids[1])) ||
         (bare(n->kids[1]) == read && ir::isNullConstant(n->kids[0]));
}

/// The condition of an if or a loop that null-tests `read`.
const ir::Node* testOf(const ir::Node& n, const ir::Node* read) {
  const ir::Node* condition = nullptr;
  if ((n.kind == K::If || n.kind == K::While) && !n.kids.empty())
    condition = n.kids.front();
  else if ((n.kind == K::For || n.kind == K::DoWhile) && n.kids.size() > 1)
    condition = n.kids[1];
  if (condition && comparesWithNull(condition, read))
    return bare(condition);
  for (const ir::Node* k : n.kids) {
    if (k) {
      if (const ir::Node* found = testOf(*k, read))
        return found;
    }
  }
  return nullptr;
}

const ir::Node* declaration(const ir::Node& n, int decl) {
  if (n.kind == K::Var && n.declId == decl)
    return &n;
  for (const ir::Node* k : n.kids) {
    if (k) {
      if (const ir::Node* found = declaration(*k, decl))
        return found;
    }
  }
  return nullptr;
}

} // namespace

void CompareBeforeAssignChecker::onUninitRead(engine::Context& context,
                                              const engine::UninitEvent& event) {
  if (context.incomplete() || !event.node || event.node->kind != K::DeclRef)
    return;
  const ir::Node* test = testOf(context.function(), event.node);
  if (!test)
    return;
  engine::Context::Report r;
  r.defect = defect(457);
  r.defect.notes.push_back("NULL comparison of uninitialized local '" + event.name +
                           "' (indeterminate value)");
  if (const ir::Node* var = declaration(context.function(), event.node->declId)) {
    analysis::DefectEvent e;
    e.kind = "decl";
    e.symbol = var->name;
    e.loc.file = var->loc.file;
    e.loc.line = static_cast<int>(var->loc.line);
    e.loc.column = static_cast<int>(var->loc.col);
    r.before.push_back(std::move(e));
  }
  r.sink = test;
  r.eventKind = "uninit";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
