// src/kagami/checkers/self_assignment.cpp — KGM-LOG-005
// implementation.

#include "checkers/self_assignment.h"

#include <string>
#include <vector>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
};

DefectEvent makeEvent(Ctx& ctx, const std::string& kind, const std::string& symbol,
                      const std::string& value, const ir::SourceLocation& loc) {
  DefectEvent e;
  e.seq = ctx.seq++;
  e.kind = kind;
  e.symbol = symbol;
  e.value = value;
  e.hasTaken = false;
  e.taken = false;
  e.loc.file = loc.file;
  e.loc.line = static_cast<int>(loc.line);
  e.loc.column = static_cast<int>(loc.col);
  return e;
}

/// Does the RHS resolve to a DeclRef of the target name, descending
/// through single-child Unexposed/ParenExpr/Cast wrappers?
bool rhsIsSelf(const ir::Node& rhs, const std::string& target) {
  const ir::Node* u = unwrapNode(&rhs);
  if (!u)
    return false;
  if (u->kind == ir::Node::Kind::DeclRef && u->name == target)
    return true;
  if (u->kind == ir::Node::Kind::Cast && u->kids.size() == 1 && u->kids.front())
    return rhsIsSelf(*u->kids.front(), target);
  return false;
}

void reportSelfAssign(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "selfassign", sym, sym + " = " + sym, loc));
  Defect d;
  d.checker.id = "KGM-LOG-005";
  d.checker.name = "SELF_ASSIGNMENT";
  d.taxonomy.cwe = {697};
  d.integrity = 3; // syntactic identity proof
  d.impact = Impact::Low;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("self-assignment '" + sym + " = " + sym + "' (no-op)");
  ctx.defects.push_back(std::move(d));
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2 && n.opSpelling == "=") {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    if (lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty() &&
        rhsIsSelf(*n.kids[1], lu->name)) {
      reportSelfAssign(lu->name, n.loc, ctx);
      return;
    }
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

SelfAssignmentChecker::SelfAssignmentChecker() {
  meta_.id = "KGM-LOG-005";
  meta_.name = "SELF_ASSIGNMENT";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "log";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<Defect> SelfAssignmentChecker::analyzeFunction(const ir::Node& fn,
                                                           AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers