// src/kagami/checkers/null_assign_then_check.h — KGM-NUL-006.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-36.
//
// v0 approach: adjacency-aware statement-order walk with a per-
// symbol pending-assignment slot map:
//   - `p = ...` / `int *p = ...` records pending[p] = pointer state
//     (T-25/T-34 lattice: Null / NonNull / Unknown).
//   - An If whose condition has a NULL-comparison shape (`p == 0`,
//     `p != 0`, `!p`, bare `p`) on a symbol with a KNOWN pending
//     state → NULL_ASSIGN_THEN_CHECK: the check's result is
//     statically known from the assignment (direction → CWE-570
//     always true / CWE-571 always false). First report per symbol
//     (dedup); the slot is consumed by the check.
//   - Any OTHER intervening statement mentioning the symbol clears
//     its pending slot (mention-scan; a true write analysis lands
//     later). Unrelated statements keep the slot.
//
// Overlap (documented): T-34 (DEAD_ERROR_CHECK) also fires on
// adjacent known-state checks — distinct defect classes (redundant
// check vs semantically determined), pinned in tests.
//
// v0 limitations: statement-order single slot per symbol (branch-
// merged path imprecision); mention-scan is conservative; unknown
// pending states stay silent. Integrity 3 (assignment adjacency
// proof), impact Low, engine Dataflow. "decl"/"assign"/"deadcheck"
// events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class NullAssignThenCheckChecker final : public analysis::Checker {
 public:
  NullAssignThenCheckChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers