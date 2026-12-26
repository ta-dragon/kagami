// src/kagami/checkers/compare_before_assign.cpp — KGM-NUL-005
// implementation.

#include "checkers/compare_before_assign.h"

#include <map>
#include <set>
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
  std::map<std::string, bool> inited; ///< local → initialized
  std::set<std::string> reported;     ///< first-compare-per-symbol dedup
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
};

DefectEvent makeEvent(Ctx& ctx, const std::string& kind, const std::string& symbol,
                      const ir::SourceLocation& loc) {
  DefectEvent e;
  e.seq = ctx.seq++;
  e.kind = kind;
  e.symbol = symbol;
  e.hasTaken = false;
  e.taken = false;
  e.loc.file = loc.file;
  e.loc.line = static_cast<int>(loc.line);
  e.loc.column = static_cast<int>(loc.col);
  return e;
}

void reportCompare(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "uninit", sym, loc));
  Defect d;
  d.checker.id = "KGM-NUL-005";
  d.checker.name = "COMPARE_BEFORE_ASSIGN";
  d.taxonomy.cwe = {457};
  d.integrity = 3; // declaration-order proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("NULL comparison of uninitialized local '" + sym + "' (indeterminate value)");
  ctx.defects.push_back(std::move(d));
}

/// True when the DeclRef carries a pointer type (best effort:
/// unknown type → true, sound).
bool isPointerTyped(const ir::Node& ref) {
  if (!ref.type)
    return true;
  return ref.type->kind == ir::Type::Kind::Pointer;
}

bool isZeroLit(const ir::Node* n) {
  return n && n->kind == ir::Node::Kind::IntegerLiteral && n->intValue && *n->intValue == 0;
}

/// NULL-comparison condition check: bare `p`, `!p`, `p == 0`,
/// `p != 0` (both operand orders) on a tracked uninitialized symbol.
void checkCondShape(const ir::Node& cond, Ctx& ctx) {
  const ir::Node* u = unwrapNode(&cond);
  if (!u)
    return;

  // Bare DeclRef.
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty()) {
    auto it = ctx.inited.find(u->name);
    if (it != ctx.inited.end() && !it->second && !ctx.reported.count(u->name) &&
        isPointerTyped(*u)) {
      ctx.reported.insert(u->name);
      reportCompare(u->name, u->loc, ctx);
    }
    return;
  }

  // !p.
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "!" && !u->kids.empty()) {
    const ir::Node* inner = unwrapNode(u->kids.front());
    if (inner && inner->kind == ir::Node::Kind::DeclRef && !inner->name.empty()) {
      auto it = ctx.inited.find(inner->name);
      if (it != ctx.inited.end() && !it->second && !ctx.reported.count(inner->name) &&
          isPointerTyped(*inner)) {
        ctx.reported.insert(inner->name);
        reportCompare(inner->name, u->loc, ctx);
      }
    }
    return;
  }

  // p == 0 / p != 0 (both orders).
  if (u->kind == ir::Node::Kind::Binary && (u->opSpelling == "==" || u->opSpelling == "!=") &&
      u->kids.size() == 2) {
    const ir::Node* a = unwrapNode(u->kids[0]);
    const ir::Node* b = unwrapNode(u->kids[1]);
    const ir::Node* sym = nullptr;
    if (a && a->kind == ir::Node::Kind::DeclRef && !a->name.empty() && isZeroLit(b))
      sym = a;
    else if (b && b->kind == ir::Node::Kind::DeclRef && !b->name.empty() && isZeroLit(a))
      sym = b;
    if (sym) {
      auto it = ctx.inited.find(sym->name);
      if (it != ctx.inited.end() && !it->second && !ctx.reported.count(sym->name)) {
        ctx.reported.insert(sym->name);
        reportCompare(sym->name, u->loc, ctx);
      }
    }
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Variable declaration.
  if (n.kind == ir::Node::Kind::Var && !n.name.empty()) {
    ctx.inited[n.name] = !n.kids.empty();
    ctx.events.push_back(makeEvent(ctx, "decl", n.name, n.loc));
    return;
  }
  // Assignment (plain or compound: the target becomes initialized).
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
      ctx.inited[lu->name] = true;
      ctx.events.push_back(makeEvent(ctx, "assign", lu->name, n.kids[1]->loc));
      return;
    }
  }
  // Inc/dec: write (target initialized).
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    const ir::Node* operand = unwrapNode(n.kids.front());
    if (operand && operand->kind == ir::Node::Kind::DeclRef && !operand->name.empty())
      ctx.inited[operand->name] = true;
    return;
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", n.kids.front()->loc));
    return;
  }
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    // NULL-comparison condition check in the CURRENT environment.
    checkCondShape(*n.kids[0], ctx);
    auto env0 = ctx.inited;

    walk(*n.kids[1], ctx);
    auto envThen = ctx.inited;

    ctx.inited = env0;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.inited;

    // Merge: AND (initialized in both branches → initialized).
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      bool stT = envThen.count(s) ? envThen[s] : (env0.count(s) && env0[s]);
      bool stE = envElse.count(s) ? envElse[s] : (env0.count(s) && env0[s]);
      ctx.inited[s] = stT && stE;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

CompareBeforeAssignChecker::CompareBeforeAssignChecker() {
  meta_.id = "KGM-NUL-005";
  meta_.name = "COMPARE_BEFORE_ASSIGN";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> CompareBeforeAssignChecker::analyzeFunction(const ir::Node& fn,
                                                                AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  // Parameters count as initialized.
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.inited[k->name] = true;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers