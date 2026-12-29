// src/kagami/checkers/deref_after_null.cpp — KGM-NUL-003 implementation.

#include "checkers/deref_after_null.h"

#include <string>

namespace kagami::checkers {

DerefAfterNullChecker::DerefAfterNullChecker()
    : PathChecker("KGM-NUL-003", "DEREF_AFTER_NULL", "null", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void DerefAfterNullChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  if (context.incomplete() || context.nullness(event.pointer) != engine::Nullness::Null ||
      !(event.pointer.flags & engine::Value::kAfterValid))
    return;
  engine::Context::Report r;
  r.defect = defect(476, "MEM03-C");
  r.defect.notes.push_back("pointer '" + event.name +
                           "' was valid, assigned null, dereferenced without check");
  r.sink = event.node;
  r.eventKind = "deref";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
