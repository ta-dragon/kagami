// src/kagami/checkers/truncated_conversion.cpp — KGM-INT-003 implementation.

#include "checkers/truncated_conversion.h"

#include "checkers/path_values.h"
#include "midend/int_type.h"

namespace kagami::checkers {

TruncatedConversionChecker::TruncatedConversionChecker()
    : PathChecker("KGM-INT-003", "TRUNCATED_CONVERSION", "int", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::Medium) {}

void TruncatedConversionChecker::onOperator(engine::Context& context,
                                            const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  const auto target = midend::intTypeOf(event.convertTo);
  if (!n || !target || !target->isSigned || target->isBool || target->width >= 64)
    return;
  if (!settled(context, *event.node))
    return;
  const Bounds v = boundsOf(context, event.lhs);
  const midend::IntRange range = midend::typeRange(*target);
  const bool explicitCast = n->kind == ir::Node::Kind::Cast;
  // An implicit conversion may keep every bit: up to the unsigned maximum.
  const long long top = explicitCast ? range.hi : 2 * range.hi + 1;
  const bool above = (v.lo && *v.lo > top) || (!explicitCast && v.hi && *v.hi > top);
  const bool below = (v.hi && *v.hi < range.lo) || (!explicitCast && v.lo && *v.lo < range.lo);
  if (!above && !below)
    return;

  engine::Context::Report r;
  r.defect = defect(197);
  const std::string from = v.str();
  r.defect.notes.push_back("conversion to '" + event.convertTo->spelling + "' (range " +
                           range.toString() + ") from range " + from + " — value truncated");
  r.sink = n;
  r.eventKind = "trunc";
  r.value = from + " -> " + range.toString();
  r.decls = declsOf(*n);
  context.report(std::move(r));
}

} // namespace kagami::checkers
