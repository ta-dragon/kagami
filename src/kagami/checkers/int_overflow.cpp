// src/kagami/checkers/int_overflow.cpp  EKGM-INT-001 implementation.

#include "checkers/int_overflow.h"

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

/// Signed overflow of one operator whose operand ranges are known.
void checkOp(const ir::Node& op, const IntWalkState& state, Ctx& ctx) {
  if (op.kind == ir::Node::Kind::Cast)
    return;
  const RangeResult r = evalInt(op, state.env);
  if (!r.overflow)
    return;
  const std::string val = r.exact.toString();
  const std::string sym = state.target.empty() ? "?" : state.target;

  ctx.events.push_back(makeEvent(ctx, "overflow", sym, val, op.loc));
  Defect d;
  d.checker.id = "KGM-INT-001";
  d.checker.name = "INTEGER_OVERFLOW";
  d.taxonomy.cwe = {190};
  d.taxonomy.standards = {{"CERT", {"INT33-C"}}, {"MISRA C++", {"0-1-1"}}, {"MISRA C", {"10.8"}}};
  d.integrity = 3; // constant-range demonstration, no path conditions
  d.impact = Impact::Medium;
  d.location.file = op.loc.file;
  d.location.line = static_cast<int>(op.loc.line);
  d.location.column = static_cast<int>(op.loc.col);
  d.function = ctx.fn->name;
  d.events = ctx.events; // snapshot so far (return event appended later)
  d.notes.push_back("demonstrable signed overflow: " + val);
  ctx.defects.push_back(std::move(d));
}

} // namespace

std::vector<Defect> IntOverflowChecker::analyzeFunction(const ir::Node& fn,
                                                        AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  IntWalkHooks hooks;
  hooks.onOperator = [&](const ir::Node& op, const IntWalkState& state) {
    checkOp(op, state, ctx);
  };
  hooks.onAssign = [&](const std::string& name, const ir::SourceLocation& loc) {
    ctx.events.push_back(makeEvent(ctx, "assign", name, "", loc));
  };
  walkIntRanges(fn, hooks);

  // Defect events: the full walk trace (v0: path trace = the whole
  // statement-order walk; per-defect truncation lands with fingerprints,
  // T-50).
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

IntOverflowChecker::IntOverflowChecker() {
  meta_.id = "KGM-INT-001";
  meta_.name = "INTEGER_OVERFLOW";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

} // namespace kagami::checkers