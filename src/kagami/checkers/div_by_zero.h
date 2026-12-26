// src/kagami/checkers/div_by_zero.h — KGM-INT-002 DIV_BY_ZERO.
//
// Spec trace: docs/spec/03-checkers.md (int category); impl 0003 T-21.
//
// v0 approach: intra-procedural constant-range walk (T-19 lattice)
// plus a branch-guard heuristic:
//   - divisor range known and containing 0 → defect (integrity 3,
//     the zero is demonstrable from constants);
//   - divisor is an untracked symbol (parameter / unknown local) and
//     the division site is NOT inside a branch whose condition
//     references it → defect (integrity 2, "possible, no guard");
//   - divisor guarded by an enclosing `if (sym ...)` or range
//     excludes 0 → clean.
//
// Events: statement-order walk trace with a "divzero" event at the
// operator (same scheme as KGM-INT-001).

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class DivByZeroChecker final : public analysis::Checker {
 public:
  DivByZeroChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers