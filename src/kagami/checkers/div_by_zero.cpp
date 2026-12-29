// src/kagami/checkers/div_by_zero.cpp — KGM-INT-002 implementation.

#include "checkers/div_by_zero.h"

#include <string>

namespace kagami::checkers {

DivByZeroChecker::DivByZeroChecker()
    : PathChecker("KGM-INT-002", "DIV_BY_ZERO", "int", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::Medium) {}

void DivByZeroChecker::onDivide(engine::Context& context, const engine::DivideEvent& event) {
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
