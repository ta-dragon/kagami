// src/kagami/checkers/dead_error_check.h — KGM-LOG-002 DEAD_ERROR_CHECK.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// An `if` whose condition has the same outcome on every feasible path of a
// completely explored function, because of values or earlier checks. Outcomes
// that only follow from an earlier dereference belong to DEREF_BEFORE_CHECK.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class DeadErrorCheckChecker final : public PathChecker {
 public:
  DeadErrorCheckChecker();
  void onCondition(engine::Context& context, const engine::ConditionSummary& event) override;
};

} // namespace kagami::checkers
