// src/kagami/checkers/truncated_conversion.cpp — KGM-INT-003
// implementation.

#include "checkers/truncated_conversion.h"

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

/// Explicit narrowing to a signed type that loses a known value. Conversions
/// to unsigned types (and bool) are defined by the language: not a defect.
void checkCastSite(const ir::Node& n, const IntWalkState& state, Ctx& ctx) {
  if (n.kind != ir::Node::Kind::Cast || n.kids.empty() || !n.kids.back())
    return;
  const auto target = intTypeOf(n);
  if (!target || !target->isSigned || target->isBool)
    return;
  const auto v = evalInt(*n.kids.back(), state.env).value;
  if (!v || fitsType(v->range, *target))
    return;
  const IntRange* r = &v->range;
  const IntRange tr = typeRange(*target);
  ctx.events.push_back(makeEvent(ctx, "trunc", "", r->toString() + " -> " + tr.toString(), n.loc));
  Defect d;
  d.checker.id = "KGM-INT-003";
  d.checker.name = "TRUNCATED_CONVERSION";
  d.taxonomy.cwe = {197};
  d.integrity = 3; // range proof
  d.impact = Impact::Medium;
  d.location.file = n.loc.file;
  d.location.line = static_cast<int>(n.loc.line);
  d.location.column = static_cast<int>(n.loc.col);
  d.function = ctx.fn->name;
  std::string spelling = n.type ? n.type->spelling : std::string("?");
  d.notes.push_back("conversion to '" + spelling + "' (range " + tr.toString() + ") from range " +
                    r->toString() + " — value truncated");
  ctx.defects.push_back(std::move(d));
}

} // namespace

TruncatedConversionChecker::TruncatedConversionChecker() {
  meta_.id = "KGM-INT-003";
  meta_.name = "TRUNCATED_CONVERSION";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> TruncatedConversionChecker::analyzeFunction(const ir::Node& fn,
                                                                AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  IntWalkHooks hooks;
  hooks.onOperator = [&](const ir::Node& n, const IntWalkState& state) {
    checkCastSite(n, state, ctx);
  };
  walkIntRanges(fn, hooks);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers