// src/kagami/checkers/null_arith.cpp — KGM-NUL-004 implementation.

#include "checkers/null_arith.h"

namespace kagami::checkers {

NullArithChecker::NullArithChecker()
    : PathChecker("KGM-NUL-004", "NULL_ARITH", "null", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void NullArithChecker::onPointerArith(engine::Context& context,
                                      const engine::PointerArithEvent& event) {
  if (context.incomplete() || context.nullness(event.pointer) != engine::Nullness::Null)
    return;
  // A field a callee cleared: what keeps the arithmetic off it is often an
  // invariant of the object that no path shows.
  if (event.pointer.isSym() && context.universe().sym(event.pointer.id).stored)
    return;
  engine::Context::Report r;
  r.defect = defect(476);
  r.defect.notes.push_back("pointer arithmetic on null pointer '" + event.name + "'");
  r.sink = event.node;
  r.eventKind = "nullarith";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
