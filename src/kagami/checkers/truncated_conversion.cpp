// src/kagami/checkers/truncated_conversion.cpp — KGM-INT-003 implementation.

#include "checkers/truncated_conversion.h"

#include "checkers/path_values.h"
#include "checkers/taint_values.h"
#include "midend/int_type.h"

namespace kagami::checkers {

TruncatedConversionChecker::TruncatedConversionChecker()
    : PathChecker("KGM-INT-003", "TRUNCATED_CONVERSION", "int", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::Medium) {}

namespace {

/// A number from outside stored in fewer bits than it may need. Characters are
/// read as characters; arithmetic is INTEGER_OVERFLOW's.
void fromInput(engine::Context& context, analysis::Defect defect,
               const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  const auto target = midend::intTypeOf(event.convertTo);
  const engine::Value& v = event.lhs;
  if (!n || !target || target->isBool || !v.isSym() || context.incomplete())
    return;
  const bool explicitCast = n->kind == ir::Node::Kind::Cast;
  if (explicitCast && !target->isSigned)
    return; // `(unsigned char)x` asks for the low bits
  const auto from = context.intType(v);
  if (!from || from->width <= target->width || from->isBool)
    return;
  const std::string& op = context.universe().sym(v.id).op;
  if (op == "+" || op == "-" || op == "*" || op == "&" || op == ">>" || op == "%")
    return;
  const auto taint = context.taintOf(v); // rand() truncates as input does
  if (!taint || taint->has(engine::Taint::kCharacter | engine::Taint::kByte |
                           engine::Taint::kGuessed))
    return;
  const Reach r = reachOf(context, v);
  const midend::IntRange range = midend::typeRange(*target);
  // An implicit conversion may keep every bit: up to the unsigned maximum.
  const long long top = explicitCast || !target->isSigned ? range.hi : 2 * range.hi + 1;
  const long long bottom = target->isSigned ? range.lo : -(range.hi / 2) - 1;
  const bool above = r.above || (r.hi && *r.hi > top);
  const bool below = r.below || (r.lo && *r.lo < bottom);
  if (!above && !below)
    return;
  engine::Context::Report report;
  report.defect = std::move(defect);
  report.sink = n;
  report.eventKind = "trunc";
  report.value = r.str() + " -> " + range.toString();
  report.decls = declsOf(*n);
  describeSource(report, *taint,
                 "is converted to '" + event.convertTo->spelling + "' without a range check");
  context.report(std::move(report));
}

} // namespace

void TruncatedConversionChecker::onOperator(engine::Context& context,
                                            const engine::OperatorEvent& event) {
  if (event.convertTo)
    fromInput(context, defect(197, "INT31-C"), event);
  const ir::Node* n = event.node;
  const auto target = midend::intTypeOf(event.convertTo);
  if (!n || !target || !target->isSigned || target->isBool || target->width >= 64)
    return;
  if (!settled(context, *event.node))
    return;
  const Bounds v = boundsOf(context, event.lhs);
  const midend::IntRange range = midend::typeRange(*target);
  const bool explicitCast = n->kind == ir::Node::Kind::Cast;
  // An implicit conversion may keep every bit: up to the unsigned maximum. So
  // may a cast which says what is wanted: of a constant (`(char)0xB0`), or one
  // between the signed and unsigned type of one width (`(int)code`).
  bool keeps = !explicitCast || declsOf(*n).empty();
  if (!keeps) {
    const auto source = context.intType(event.lhs);
    keeps = source && source->width <= target->width;
  }
  const long long top = keeps ? 2 * range.hi + 1 : range.hi;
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
