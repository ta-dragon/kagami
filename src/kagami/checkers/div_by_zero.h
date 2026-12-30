// src/kagami/checkers/div_by_zero.h — KGM-INT-002 DIV_BY_ZERO.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// An integer division where the path shows that the divisor can be zero: it
// is zero, or a check on the path admits zero. An unconstrained value is not
// evidence — unless it is data from outside the program or rand(), which may
// be zero until a condition says otherwise; then a floating-point divisor
// counts too.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class DivByZeroChecker final : public PathChecker {
 public:
  DivByZeroChecker();
  void onDivide(engine::Context& context, const engine::DivideEvent& event) override;
};

} // namespace kagami::checkers
