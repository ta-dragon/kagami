// src/kagami/checkers/use_after_free.cpp — KGM-MEM-003 implementation.

#include "checkers/use_after_free.h"

#include <string>

namespace kagami::checkers {

UseAfterFreeChecker::UseAfterFreeChecker()
    : PathChecker("KGM-MEM-003", "USE_AFTER_FREE", "mem", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void UseAfterFreeChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  const engine::Object* object = context.objectAt(event.target);
  if (!object || object->status != engine::Object::Status::Freed)
    return;
  const std::string token = context.token(context.universe().rootOf(event.target));
  engine::Context::Report r;
  r.defect = defect(416);
  r.defect.notes.push_back("pointer '" + event.name + "' references freed object" +
                           (token.empty() ? "" : " " + token));
  r.sink = event.node;
  r.cause = object->freeNode;
  r.eventKind = "uaf";
  r.symbol = event.name;
  r.value = token;
  r.region = context.universe().rootOf(event.target);
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
