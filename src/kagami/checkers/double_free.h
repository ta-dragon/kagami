// src/kagami/checkers/double_free.h — KGM-MEM-004 DOUBLE_FREE.
//
// Spec trace: docs/spec/03-checkers.md (mem category); docs/impl/0003
// T-28.
//
// v0 approach: intra-procedural heap-object tracking (statement-order
// walk, T-26/T-27 machinery):
//   - p = malloc/calloc/realloc → fresh token (realloc consumes the
//     target's old token); p = q → alias; p = anything else →
//     dropped (so free(p) after p = 0 is free(NULL) — a legal no-op,
//     not a double free).
//   - free(p): token already freed → DOUBLE_FREE at the second free's
//     location; otherwise the token is marked freed. Aliases share
//     tokens, so free(p); free(q) with q = p is caught.
//
// Partition: T-27 (USE_AFTER_FREE) reports uses of freed tokens;
// T-28 reports the second free itself — uafDouble (kgm_021) fires
// T-28 only (pinned in tests).
//
// v0 limitations: statement-order walk (path-precise later).
// Integrity 2, CWE-415, CERT MEM03-C, impact High. "alloc"/"free"/
// "doublefree" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class DoubleFreeChecker final : public analysis::Checker {
 public:
  DoubleFreeChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers