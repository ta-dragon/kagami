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
  const Bounds v = boundsOf(context, event.lhs);
  const midend::IntRange range = midend::typeRange(*target);
  const bool explicitCast = n->kind == ir::Node::Kind::Cast;
  if (explicitCast) {
    if (!(v.lo && *v.lo > range.hi) && !(v.hi && *v.hi < range.lo))
      return;
  } else {
    const long long bits = 2 * range.hi + 1; // the unsigned maximum
    if (!(v.hi && *v.hi > bits) && !(v.lo && *v.lo < range.lo))
      return;
  }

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
