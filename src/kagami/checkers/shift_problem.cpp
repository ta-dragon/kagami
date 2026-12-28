// src/kagami/checkers/shift_problem.cpp — KGM-INT-005 implementation.

#include "checkers/shift_problem.h"

#include <string>
#include <vector>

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

/// Bit width of a shift: the promoted type of the left operand (32 when
/// unknown).
unsigned shiftWidth(const ir::Node& shift) {
  auto t = intTypeOf(*unwrapExpr(shift.kids[0]));
  if (!t)
    t = intTypeOf(shift);
  return t ? promoteType(*t).width : 32;
}

void reportShift(const std::string& dir, const IntRange& amount, unsigned width,
                 const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "shift", "", dir, loc));
  Defect d;
  d.checker.id = "KGM-INT-005";
  d.checker.name = "SHIFT_PROBLEM";
  d.taxonomy.cwe = {758};
  d.integrity = 3; // range proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back(dir == "negative" ? "shift amount range " + amount.toString() +
                                            " goes negative (width " + std::to_string(width) + ")"
                                      : "shift amount range " + amount.toString() +
                                            " reaches or exceeds width " + std::to_string(width));
  ctx.defects.push_back(std::move(d));
}

/// Shift sites: << >> <<= >>=.
void checkShift(const ir::Node& n, const IntWalkState& state, Ctx& ctx) {
  if (n.kind != ir::Node::Kind::Binary || n.kids.size() < 2)
    return;
  if (n.opSpelling != "<<" && n.opSpelling != ">>" && n.opSpelling != "<<=" &&
      n.opSpelling != ">>=")
    return;
  const auto amount = evalInt(*n.kids[1], state.env).value;
  if (!amount || amount->range.isEmpty())
    return;
  const unsigned width = shiftWidth(n);
  if (amount->range.lo < 0)
    reportShift("negative", amount->range, width, n.loc, ctx);
  else if (static_cast<long long>(width) <= amount->range.hi)
    reportShift("big", amount->range, width, n.loc, ctx);
}

} // namespace

ShiftProblemChecker::ShiftProblemChecker() {
  meta_.id = "KGM-INT-005";
  meta_.name = "SHIFT_PROBLEM";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> ShiftProblemChecker::analyzeFunction(const ir::Node& fn,
                                                         AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  IntWalkHooks hooks;
  hooks.onOperator = [&](const ir::Node& n, const IntWalkState& state) {
    checkShift(n, state, ctx);
  };
  walkIntRanges(fn, hooks);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers