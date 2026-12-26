// src/kagami/checkers/deref_after_null.h — KGM-NUL-003 DEREF_AFTER_NULL.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-24.
//
// v0 approach: intra-procedural pointer lattice {Unknown, Null,
// Valid} + a per-symbol wasValid history flag, walked in statement
// order (T-22 machinery):
//   - p = 0 → Null;  p = &x / malloc-family → Valid (+wasValid);
//     p = q → copy state + history;  else Unknown.
//   - Branch facts (if (p) / !p / p == 0 / p != 0) set the state in
//     branch subtrees; merge = equal keep / differ Unknown, wasValid
//     = union.
//   - Deref (`*p` / `p->f`) with state Null AND wasValid → defect
//     "previously valid, nulled, dereferenced" (integrity 3).
//     Null without wasValid belongs to FORWARD_NULL (T-22) — the
//     two checkers partition the null-deref space.
//
// Events: statement-order walk trace with a "deref" event.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class DerefAfterNullChecker final : public analysis::Checker {
 public:
  DerefAfterNullChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers