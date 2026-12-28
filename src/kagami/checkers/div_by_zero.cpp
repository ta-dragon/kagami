// src/kagami/checkers/div_by_zero.cpp — KGM-INT-002 implementation.

#include "checkers/div_by_zero.h"

#include "midend/int_walk.h"

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;
using namespace kagami::midend;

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

/// Record a DIV_BY_ZERO defect at the operator.
void reportDivZero(const ir::Node& op, Ctx& ctx, const std::string& target, bool certain,
                   const std::string& note) {
  std::string sym = target.empty() ? "?" : target;
  ctx.events.push_back(makeEvent(ctx, "divzero", sym, "", op.loc));
  Defect d;
  d.checker.id = "KGM-INT-002";
  d.checker.name = "DIV_BY_ZERO";
  d.taxonomy.cwe = {369};
  d.taxonomy.standards = {{"CERT", {"INT34-C"}}};
  d.integrity = certain ? 3 : 2;
  d.impact = Impact::Medium;
  d.location.file = op.loc.file;
  d.location.line = static_cast<int>(op.loc.line);
  d.location.column = static_cast<int>(op.loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back(note);
  ctx.defects.push_back(std::move(d));
}

/// Check one / or % operator node (compound forms: known divisor only).
void checkDivOp(const ir::Node& op, const IntWalkState& state, Ctx& ctx) {
  if (op.kind != ir::Node::Kind::Binary || op.kids.size() < 2)
    return;
  const bool plain = op.opSpelling == "/" || op.opSpelling == "%";
  if (!plain && op.opSpelling != "/=" && op.opSpelling != "%=")
    return;
  // Scope of v0 (spec T-21): divisions that compute a variable. The guard
  // heuristic does not understand `&&` or early returns elsewhere.
  if (state.target.empty())
    return;

  const auto rhs = evalInt(*op.kids[1], state.env).value;
  if (rhs) {
    if (rhs->range.contains(0))
      reportDivZero(op, ctx, state.target, true, "divisor range contains 0");
    return; // range known, zero excluded (or reported)
  }
  // Untracked symbol divisor: guarded by an enclosing condition?
  const ir::Node* ru = unwrapExpr(op.kids[1]);
  if (plain && ru && ru->kind == ir::Node::Kind::DeclRef && !ru->name.empty()) {
    if (!state.guarded.count(ru->name))
      reportDivZero(op, ctx, state.target, false, "divisor may be zero (no guard)");
  }
  // Else: untracked expression divisor → v0 skips.
}

} // namespace

DivByZeroChecker::DivByZeroChecker() {
  meta_.id = "KGM-INT-002";
  meta_.name = "DIV_BY_ZERO";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DivByZeroChecker::analyzeFunction(const ir::Node& fn,
                                                      AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  IntWalkHooks hooks;
  hooks.onOperator = [&](const ir::Node& op, const IntWalkState& state) {
    checkDivOp(op, state, ctx);
  };
  hooks.onAssign = [&](const std::string& name, const ir::SourceLocation& loc) {
    ctx.events.push_back(makeEvent(ctx, "assign", name, "", loc));
  };
  walkIntRanges(fn, hooks);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers