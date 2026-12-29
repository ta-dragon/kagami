// src/kagami/checkers/int_overflow.h — KGM-INT-001 INTEGER_OVERFLOW.
//
// Signed + - * ++ -- and unary minus whose result can leave the type of the
// operation, judged on the operand bounds the path has evidence for. Unsigned
// wraparound is defined and not reported.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class IntOverflowChecker final : public PathChecker {
 public:
  IntOverflowChecker();

  void onOperator(engine::Context& context, const engine::OperatorEvent& event) override;
};

} // namespace kagami::checkers
