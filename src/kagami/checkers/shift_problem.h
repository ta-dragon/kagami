// src/kagami/checkers/shift_problem.h — KGM-INT-005 SHIFT_PROBLEM.
//
// `<< >> <<= >>=` whose amount the path shows can be negative, or can reach
// the width of the promoted left operand.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class ShiftProblemChecker final : public PathChecker {
 public:
  ShiftProblemChecker();

  void onOperator(engine::Context& context, const engine::OperatorEvent& event) override;
};

} // namespace kagami::checkers
