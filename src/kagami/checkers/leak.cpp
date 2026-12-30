// src/kagami/checkers/leak.cpp — KGM-MEM-001 implementation.

#include "checkers/leak.h"

#include <string>

namespace kagami::checkers {

LeakChecker::LeakChecker()
    : PathChecker("KGM-MEM-001", "LEAK", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::Medium) {}

void LeakChecker::onLeak(engine::Context& context, const engine::LeakEvent& event) {
  if (engine::isResource(event.object.family) || event.reallocation || context.incomplete())
    return;
  const std::string token = context.token(event.region);
  engine::Context::Report r;
  r.defect = defect(401, "MEM03-C");
  r.defect.notes.push_back("heap object " + token + " never freed");
  r.sink = event.object.allocNode;
  r.eventAt = event.exitNode;
  r.eventKind = "leak";
  r.value = token;
  r.region = event.region;
  context.report(std::move(r));
}

} // namespace kagami::checkers
