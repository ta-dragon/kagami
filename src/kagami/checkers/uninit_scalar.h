// src/kagami/checkers/uninit_scalar.h — KGM-UNINIT-001 UNINIT_SCALAR.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/impl/0003
// T-29.
//
// v0 approach: intra-procedural definite-assignment walk (statement
// order, T-11/T-14 lineage):
//   - Locals tracked in a per-function initialized map. `int x;`
//     (no initializer) → false; `int x = ...` → true; parameters →
//     true (seeded).
//   - Assignments: plain `x = v` writes (no read); compound `x += v`
//     and `x++`/`x--` read AND write; any other DeclRef position
//     (RHS, return value, condition, call argument, member base) is
//     a read.
//   - Read of an uninitialized local → defect at the read site.
//     First read per symbol reported (deduplicated).
//   - Branches: condition reads checked; branch states merge with
//     AND (assigned in both → initialized; no-else → maybe not).
//
// v0 limitations: function-scope map (no block scoping); untracked
// names (globals, callees, unknowns) skipped. Integrity 3
// (declaration-order proof), CWE-457. "decl"/"assign"/"uninit"
// events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UninitScalarChecker final : public analysis::Checker {
 public:
  UninitScalarChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers