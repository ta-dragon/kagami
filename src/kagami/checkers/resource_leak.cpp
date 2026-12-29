// src/kagami/checkers/resource_leak.cpp — KGM-MEM-002 implementation.

#include "checkers/resource_leak.h"

#include <string>

namespace kagami::checkers {

ResourceLeakChecker::ResourceLeakChecker()
    : PathChecker("KGM-MEM-002", "RESOURCE_LEAK", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::Medium) {}

void ResourceLeakChecker::onLeak(engine::Context& context, const engine::LeakEvent& event) {
  if (!engine::isResource(event.object.family) || event.reallocation || context.incomplete())
    return;
  const std::string token = context.token(event.region);
  engine::Context::Report r;
  r.defect = defect(404);
  if (event.object.family != engine::Family::Mapping)
    r.defect.taxonomy.cwe.push_back(775);
  r.defect.notes.push_back("resource " + token + " never released");
  r.sink = event.object.allocNode;
  r.eventAt = event.exitNode;
  r.eventKind = "leak";
  r.value = token;
  r.region = event.region;
  context.report(std::move(r));
}

} // namespace kagami::checkers
