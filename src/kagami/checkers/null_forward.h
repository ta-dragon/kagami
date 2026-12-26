// src/kagami/checkers/null_forward.h — KGM-NUL-001 FORWARD_NULL.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-22.
//
// v0 approach: intra-procedural 3-value pointer lattice
// (Unknown / Null / NonNull) walked in statement order:
//   - p = 0 / NULL → Null;  p = &x → NonNull;  p = malloc/calloc/
//     realloc(...) → NonNull (v0 summary);  p = q → copy;  else
//     Unknown.
//   - Branch facts: `if (p)`, `if (!p)`, `p == 0`, `p != 0` set the
//     pointer's state inside the then/else subtrees; branch states
//     merge after the if (differ → Unknown).
//   - Deref sites: `*p` (read or write) and `p->f` (MemberRef base)
//     with state Null → defect at the deref location.
//
// Events: statement-order walk trace with a "deref" event (T-20/21
// scheme).

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class NullForwardChecker final : public analysis::Checker {
 public:
  NullForwardChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers