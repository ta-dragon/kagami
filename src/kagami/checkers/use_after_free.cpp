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
  const bool descriptor = object->family == engine::Family::Descriptor;
  r.defect = defect(descriptor ? 910 : 416);
  if (engine::isResource(object->family))
    r.defect.taxonomy.cwe.push_back(672);
  r.defect.notes.push_back(descriptor ? "descriptor '" + event.name + "' used after close"
                                      : "pointer '" + event.name + "' references freed object" +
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

void UseAfterFreeChecker::onHandleUse(engine::Context& context, const engine::DerefEvent& event) {
  onDeref(context, event);
}

void UseAfterFreeChecker::onReturn(engine::Context& context, const engine::ReturnEvent& event) {
  if (!event.value.isSym())
    return;
  const engine::SymInfo& info = context.universe().sym(event.value.id);
  if (!info.pointer || !info.region)
    return;
  const engine::Object* object = context.objectAt(info.region);
  if (!object || object->status != engine::Object::Status::Freed)
    return;
  engine::Context::Report r;
  r.defect = defect(416);
  const std::string token = context.token(info.region);
  r.defect.notes.push_back("freed object" + (token.empty() ? "" : " " + token) + " returned");
  r.sink = event.node;
  r.cause = object->freeNode;
  r.eventKind = "uaf";
  r.value = token;
  r.region = info.region;
  context.report(std::move(r));
}

} // namespace kagami::checkers
