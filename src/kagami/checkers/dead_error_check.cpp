// src/kagami/checkers/dead_error_check.cpp — KGM-LOG-002 implementation.

#include "checkers/dead_error_check.h"

#include <string>

namespace kagami::checkers {

DeadErrorCheckChecker::DeadErrorCheckChecker()
    : PathChecker("KGM-LOG-002", "DEAD_ERROR_CHECK", "log", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Low) {}

void DeadErrorCheckChecker::onCondition(engine::Context& context,
                                        const engine::ConditionSummary& event) {
  // A macro's generic test going one way here is what such tests do.
  if (event.fromDeref || event.fromLength || event.inMacro)
    return;
  const char* direction = event.outcome ? "always true" : "always false";
  std::string basis;
  if (event.pointerSubject && event.nullness != engine::Nullness::Unknown)
    basis = event.nullness == engine::Nullness::Null ? "pointer state: null"
                                                     : "pointer state: non-null";
  else if (!event.rangeText.empty())
    basis = "range " + event.rangeText;
  engine::Context::Report r;
  r.defect = defect(event.outcome ? 571 : 570);
  r.defect.notes.push_back("error check on '" + event.subject + "' is " + direction +
                           (basis.empty() ? "" : " (" + basis + ")"));
  r.sink = event.node;
  r.eventKind = "deadcheck";
  r.symbol = event.subject;
  r.value = direction;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
