// src/kagami/checkers/compare_before_assign.h — KGM-NUL-005.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-35.
//
// v0 approach: definite-assignment walk (T-29/T-11 lineage) +
// NULL-comparison condition shapes (T-34 condition recognition):
//   - per-function initialized map; `int *p;` → false, `p = ...` →
//     true, params seeded true; branches merge with AND.
//   - If conditions with a NULL-comparison shape (`p == 0`, `p != 0`,
//     `!p`, bare `p`) on a tracked UNINITIALIZED symbol →
//     COMPARE_BEFORE_ASSIGN (the comparison reads an indeterminate
//     value). First comparison per symbol reported (dedup).
//   - Bare/`!` shapes require a pointer type when the IR type is
//     known; `== 0` / `!= 0` fire for any tracked symbol.
//
// Overlap (documented): T-29 (UNINIT_SCALAR) also reports the
// underlying DeclRef read in the condition — distinct defect classes
// at the same location (pinned in tests).
//
// v0 limitations: direct If-condition shapes only (NULL comparisons
// nested in expressions, `p = q` propagation of uninitializedness,
// loop-carried cases land later). Function-scope map. Integrity 3
// (declaration-order proof), CWE-457, engine Dataflow. "decl"/
// "assign"/"uninit" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class CompareBeforeAssignChecker final : public analysis::Checker {
 public:
  CompareBeforeAssignChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers