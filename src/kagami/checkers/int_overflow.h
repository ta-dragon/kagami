// src/kagami/checkers/int_overflow.h — KGM-INT-001 INTEGER_OVERFLOW.
//
// Spec trace: docs/spec/03-checkers.md (int category), docs/spec/04
// §4 (defect model); impl 0003 T-20.
//
// v0 approach: intra-procedural constant-range walk. Locals with
// literal-initialized chains get precise IntRanges (T-19 lattice);
// every +/-/* operand pair with both ranges known is checked with the
// saturating interval arithmetic — a demonstrable signed overflow
// (endpoint saturation) is a defect at the operator's location.
// Parameters, casts and unknowns degrade to "no range" → skipped
// (conservative; branch-constraint refinement lands with the path
// conditions). Unary minus is checked too (-LLONG_MIN).
//
// Events (spec 04 §4): declaration/assignment chain in statement
// order, an "overflow" event at the operator, and the final "return"
// observation.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class IntOverflowChecker final : public analysis::Checker {
 public:
  IntOverflowChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers