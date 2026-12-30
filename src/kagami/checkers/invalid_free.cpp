// src/kagami/checkers/invalid_free.cpp — KGM-MEM-005 implementation.

#include "checkers/invalid_free.h"

#include <string>

namespace kagami::checkers {

InvalidFreeChecker::InvalidFreeChecker()
    : PathChecker("KGM-MEM-005", "INVALID_FREE", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void InvalidFreeChecker::onInvalidRelease(engine::Context& context,
                                          const engine::InvalidReleaseEvent& event) {
  if (context.incomplete())
    return; // an unparsed type leaves the value unknown
  const bool inside = event.cwe == 761;
  engine::Context::Report r;
  r.defect = defect(event.cwe, "MEM34-C");
  r.defect.notes.push_back("'" + event.name +
                           (inside ? "' does not point to the start of the allocated block"
                                   : "' does not point to heap memory"));
  r.sink = event.node;
  r.eventKind = "invalidfree";
  r.symbol = event.name;
  r.region = event.target;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
