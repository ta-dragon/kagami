// src/kagami/checkers/truncated_conversion.h — KGM-INT-003.
//
// Spec trace: docs/spec/03-checkers.md (int category); docs/impl/0003
// T-39.
//
// v0 approach: range tracking (T-31 machinery) + explicit Cast sites:
//   - Integer ranges per symbol (Var init / assignment propagation).
//   - CastExpr `(T)expr` with a known operand range and a known
//     target type: operand range outside the target's value range →
//     TRUNCATED_CONVERSION at the cast location. Target ranges from
//     Type::sizeBytes + signedness (Kind); char treated as signed
//     (x86 convention; spelling fidelity later).
//
// Partition/limitations (documented): EXPLICIT casts only — implicit
// assignment conversions (`char c = x;`) carry no Cast node in the
// IR (probe-verified) and land with implicit-conversion tracking.
// Untracked operand ranges stay silent. Integrity 3 (range proof),
// CWE-197 (Numeric Truncation), impact Medium, engine Symbolic.
// "trunc" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class TruncatedConversionChecker final : public analysis::Checker {
 public:
  TruncatedConversionChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers