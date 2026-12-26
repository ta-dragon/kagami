// src/kagami/checkers/use_after_free.h — KGM-MEM-003 USE_AFTER_FREE.
//
// Spec trace: docs/spec/03-checkers.md (mem category); docs/impl/0003
// T-27.
//
// v0 approach: intra-procedural heap-object tracking (statement-order
// walk, T-26 machinery):
//   - p = malloc/calloc → fresh token (alive); p = q → alias (same
//     token); p = anything else → dropped.
//   - free(p) → token freed; the variable KEEPS the token (dangling)
//     so later uses resolve.
//   - Use sites: `*p` deref and `p->f` member base with a freed
//     token → defect at the use location. (Index bases skipped, v0.)
//   - free is NOT a use: a second free(p) belongs to DOUBLE_FREE
//     (T-28) — this checker stays silent (partition pinned in tests).
//
// v0 limitations: statement-order walk (free-before-use in walk order
// stands in for path order; path-precise UAF lands with engine path
// states). Integrity 2, CWE-416, impact High. "alloc"/"free"/"uaf"
// events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UseAfterFreeChecker final : public analysis::Checker {
 public:
  UseAfterFreeChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers