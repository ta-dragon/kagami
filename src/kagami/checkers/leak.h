// src/kagami/checkers/leak.h — KGM-MEM-001 LEAK.
//
// Spec trace: docs/spec/03-checkers.md (mem category); docs/impl/0003
// T-26.
//
// v0 approach: intra-procedural heap-object tracking (statement-order
// walk, T-16 heap-token scheme):
//   - p = malloc/calloc/realloc(...) → fresh heap token (alloc site
//     recorded); realloc additionally consumes the target's old token
//     (marked freed — realloc owns it).
//   - p = q → alias (same token); p = anything else → reference
//     dropped.
//   - free(p) with p resolving to a token → that token freed (free
//     through aliases works: ptrs propagate).
//   - End of function: every token never freed → LEAK defect at the
//     allocation site (reassignment / null-without-free both leave
//     the old token unfreed → reported).
//
// v0 limitations (documented): statement-order walk, so a free on
// ANY path clears the token (path-precise leak analysis lands with
// the engine's path states); frees through unresolvable expressions
// (free(getPtr())) are invisible. Integrity 2.
//
// Events: statement-order walk trace with "alloc" / "free" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class LeakChecker final : public analysis::Checker {
 public:
  LeakChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers