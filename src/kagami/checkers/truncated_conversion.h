// src/kagami/checkers/truncated_conversion.h — KGM-INT-003 TRUNCATED_CONVERSION.
//
// A conversion to a signed integer type that loses the value:
//   - an explicit cast whose operand is certainly outside the type;
//   - an implicit one (initialization, assignment, return) whose value can
//     need more bits than the type has, signed or unsigned (`char c = 0xff`
//     keeps its bits and is not reported).
// Conversions to unsigned types and bool are defined by the language.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class TruncatedConversionChecker final : public PathChecker {
 public:
  TruncatedConversionChecker();

  void onOperator(engine::Context& context, const engine::OperatorEvent& event) override;
};

} // namespace kagami::checkers
