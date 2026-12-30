// src/kagami/checkers/null_assign_then_check.cpp — KGM-NUL-006 implementation.

#include "checkers/null_assign_then_check.h"

#include <string>

namespace kagami::checkers {

NullAssignThenCheckChecker::NullAssignThenCheckChecker()
    : PathChecker("KGM-NUL-006", "NULL_ASSIGN_THEN_CHECK", "null", analysis::EngineKind::Dataflow,
                  3, analysis::Impact::Low) {}

void NullAssignThenCheckChecker::onCondition(engine::Context& context,
                                             const engine::ConditionSummary& event) {
  if (!event.nullTest || !event.pointerSubject || !event.freshAssignment ||
      event.nullness == engine::Nullness::Unknown)
    return;
  const char* direction = event.outcome ? "always true" : "always false";
  engine::Context::Report r;
  r.defect = defect(event.outcome ? 571 : 570);
  r.defect.notes.push_back("NULL check of '" + event.subject +
                           "' immediately after assignment (state: " +
                           (event.nullness == engine::Nullness::Null ? "null" : "non-null") +
                           "; check " + direction + ")");
  r.sink = event.node;
  r.eventKind = "deadcheck";
  r.symbol = event.subject;
  r.value = direction;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
