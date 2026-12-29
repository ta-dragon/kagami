// src/kagami/checkers/double_free.cpp — KGM-MEM-004 implementation.

#include "checkers/double_free.h"

#include <string>

namespace kagami::checkers {

DoubleFreeChecker::DoubleFreeChecker()
    : PathChecker("KGM-MEM-004", "DOUBLE_FREE", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void DoubleFreeChecker::onRelease(engine::Context& context, const engine::ReleaseEvent& event) {
  if (event.before.status != engine::Object::Status::Freed)
    return;
  const std::string token = context.token(event.target);
  engine::Context::Report r;
  const bool resource = engine::isResource(event.family);
  r.defect = defect(resource ? 675 : 415, resource ? "FIO46-C" : "MEM03-C");
  if (resource)
    r.defect.taxonomy.cwe.push_back(1341);
  r.defect.notes.push_back((token.empty() ? "object" : "object " + token) +
                           (resource ? " closed twice via '" : " freed twice via '") + event.name +
                           "'");
  r.sink = event.node;
  r.cause = event.before.freeNode;
  r.eventKind = "doublefree";
  r.symbol = event.name;
  r.value = token;
  r.region = event.target;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
