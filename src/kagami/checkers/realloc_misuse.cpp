// src/kagami/checkers/realloc_misuse.cpp — KGM-API-004 implementation.

#include "checkers/realloc_misuse.h"

#include <string>

namespace kagami::checkers {

ReallocMisuseChecker::ReallocMisuseChecker()
    : PathChecker("KGM-API-004", "REALLOC_MISUSE", "api", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void ReallocMisuseChecker::onLeak(engine::Context& context, const engine::LeakEvent& event) {
  if (!event.reallocation || context.incomplete())
    return;
  engine::Context::Report r;
  r.defect = defect(401, "MEM04-C");
  r.defect.notes.push_back("realloc result overwrites its argument: the block is lost on failure");
  r.sink = event.reallocation;
  r.eventAt = event.exitNode;
  r.eventKind = "leak";
  r.region = event.region;
  context.report(std::move(r));
}

} // namespace kagami::checkers
