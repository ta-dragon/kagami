// src/kagami/checkers/null_assign_then_check.h — KGM-NUL-006 NULL_ASSIGN_THEN_CHECK.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// A null test of a pointer whose value was assigned on every path and not
// used since, so that the assignment alone decides the test.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class NullAssignThenCheckChecker final : public PathChecker {
 public:
  NullAssignThenCheckChecker();
  void onCondition(engine::Context& context, const engine::ConditionSummary& event) override;
};

} // namespace kagami::checkers
