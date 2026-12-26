// src/kagami/checkers/dead_error_check.h — KGM-LOG-002.
//
// Spec trace: docs/spec/03-checkers.md (log category); docs/impl/0003
// T-34.
//
// v0 approach: fact-driven condition evaluation (statement-order
// walk; T-22 pointer lattice + T-18/T-19 range lattice):
//   - Pointer states (Unknown/Null/NonNull): p = 0 / &x / malloc-
//     family / copy; branch facts + merge (T-22 machinery).
//   - Integer ranges: assignments / ++/-- propagation (T-31
//     machinery).
//   - If conditions evaluated in the CURRENT environment:
//     - pointer shapes (`p == 0`, `p != 0`, `!p`, bare `p`) with a
//       known state → determined;
//     - integer-vs-constant shapes (`x <op> C`, both operand orders)
//       with a known range → determined when the whole range
//       satisfies or falsifies the comparison.
//   - Determined condition → DEAD_ERROR_CHECK: always FALSE → the
//     error branch is dead (CWE-571); always TRUE → the check is
//     vacuous (CWE-570).
//
// v0 limitations: constant/singleton constants only (an untracked
// rc = produce(n) stays silent); bare-integer truthiness via range
// zero-crossing; compound assigns update ranges only. Integrity 3
// (lattice proof), impact Low, engine Dataflow. "deadcheck" events
// (value = "always true" / "always false").

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class DeadErrorCheckChecker final : public analysis::Checker {
 public:
  DeadErrorCheckChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers