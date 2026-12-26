// src/kagami/checkers/uninit_ptr.h — KGM-UNINIT-002 UNINIT_PTR.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/impl/0003
// T-30.
//
// v0 approach: intra-procedural definite-assignment walk (statement
// order, T-29 machinery), but reporting only POINTER uses:
//   - deref `*p` and member base `p->f` with p an uninitialized
//     tracked local → defect at the use location;
//   - free(p) with p uninitialized → defect (free is a pointer use);
//   - p = malloc-family / &x / q → initialized; compound assign and
//     ++/-- read AND write.
//
// Partition: T-29 (UNINIT_SCALAR) reports scalar reads (RHS, return,
// args, conditions); T-30 reports pointer derefs / member bases /
// free of uninitialized pointers. A plain scalar read fires T-29
// only (pinned in tests).
//
// v0 limitations: use sites are deref / member / free-arg (branch
// truthiness of p, pointer arithmetic, and uses through untracked
// expressions belong elsewhere); function-scope map. Integrity 3
// (declaration-order proof), CWE-457. "decl"/"assign"/"uninit"
// events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UninitPtrChecker final : public analysis::Checker {
 public:
  UninitPtrChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers