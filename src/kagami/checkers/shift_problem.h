// src/kagami/checkers/shift_problem.h — KGM-INT-005 SHIFT_PROBLEM.
//
// Spec trace: docs/spec/03-checkers.md (int category); docs/impl/0003
// T-40.
//
// v0 approach: range tracking (T-31 machinery) + shift sites:
//   - Binary `<<` / `>>` / `<<=` / `>>=` with a known shift-amount
//     range: amount < 0 → NEGATIVE shift (UB); amount hi >= width →
//     shift of/beyond the width (UB). Width from the result type's
//     sizeBytes (fallback: left operand type, then 32).
//   - Untracked amount ranges stay silent.
//
// Integrity 3 (range proof), CWE-758 (reliance on undefined
// behavior), impact Medium, engine Symbolic. "shift" events (value =
// direction).

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class ShiftProblemChecker final : public analysis::Checker {
 public:
  ShiftProblemChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers