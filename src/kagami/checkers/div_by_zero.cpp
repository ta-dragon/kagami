// src/kagami/checkers/div_by_zero.cpp — KGM-INT-002 implementation.

#include "checkers/div_by_zero.h"

#include "checkers/taint_values.h"

#include <string>

namespace kagami::checkers {

DivByZeroChecker::DivByZeroChecker()
    : PathChecker("KGM-INT-002", "DIV_BY_ZERO", "int", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::Medium) {}

namespace {

/// `1 << level`, `128 << shift`: a constant moved up is not zero, unless the
/// shift itself is already undefined.
bool shiftedConstant(const engine::Context& context, const engine::Value& v, int depth = 0) {
  if (v.kind == engine::Value::Kind::Int)
    return depth > 0 && v.bits != 0;
  if (!v.isSym() || depth > 4)
    return false;
  const auto& info = context.universe().sym(v.id);
  const bool through = info.op == "<<" || info.op.rfind("cast", 0) == 0;
  return through && !info.args.empty() && shiftedConstant(context, info.args[0], depth + 1);
}

/// A divisor from outside that no condition keeps away from zero, or the
/// literal 0.0.
bool fromInput(engine::Context& context, const engine::DivideEvent& event,
               const analysis::Defect& base) {
  const engine::Value& d = event.divisor;
  if (context.incomplete() || shiftedConstant(context, d))
    return false;
  const auto taint = context.taintOf(d);
  bool zero = false;
  if (event.floating && d.isSym()) {
    const ir::Node* source = context.universe().sym(d.id).source;
    zero = source && source->floatValue == 0.0;
  }
  if (zero) {
    // `fabs(data) > 0.000001` guards the initial value as well as the input.
    if (taint && taint->has(engine::Taint::kZero | engine::Taint::kLow | engine::Taint::kHigh))
      return false;
  } else {
    if (!taint || (!taint->external() && !taint->has(engine::Taint::kRandom)))
      return false;
    if (event.floating) {
      if (taint->has(engine::Taint::kZero | engine::Taint::kLow | engine::Taint::kHigh))
        return false;
    } else {
      const Reach r = reachOf(context, d);
      const engine::Facts* facts = context.facts(d);
      if (taint->has(engine::Taint::kZero) || !r.lo || !r.hi || *r.lo > 0 || *r.hi < 0 ||
          (facts && engine::contains(facts->excluded, 0LL)))
        return false;
    }
  }
  engine::Context::Report r;
  r.defect = base;
  r.defect.integrity = 3;
  r.sink = event.node;
  r.eventKind = "divzero";
  r.symbol = event.name;
  r.decls = event.decls;
  if (zero)
    r.defect.notes.push_back("divisor '" + event.name + "' is 0.0");
  else
    describeSource(r, *taint, "divides, and no check keeps it away from zero");
  context.report(std::move(r));
  return true;
}

} // namespace

void DivByZeroChecker::onDivide(engine::Context& context, const engine::DivideEvent& event) {
  if (fromInput(context, event, defect(369, "INT34-C")) || event.floating)
    return;
  const auto range = context.range(event.divisor);
  if (!range || !range->contains(0))
    return;
  const bool certain = range->lo == 0 && range->hi == 0;
  if (!certain) {
    const engine::Facts* facts = context.facts(event.divisor);
    if (!facts || !facts->zeroAdmitted || engine::contains(facts->excluded, 0LL))
      return;
  }
  engine::Context::Report r;
  r.defect = defect(369, "INT34-C");
  r.defect.integrity = certain ? 3 : 2;
  r.defect.notes.push_back(certain ? "divisor '" + event.name + "' is zero"
                                   : "divisor '" + event.name + "' may be zero");
  r.sink = event.node;
  r.eventKind = "divzero";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
