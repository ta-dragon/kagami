// src/kagami/checkers/off_by_one.h — KGM-BUF-003 OFF_BY_ONE.
//
// Spec trace: docs/spec/03-checkers.md (buf category); docs/impl/0003
// T-38.
//
// v0 approach: loop-bound pattern analysis (T-31 bound extraction
// machinery; NO subscript check — this is the bound-level partner):
//   - Buffer lengths: `int buf[N];` locals with constant arraySize
//     (function-wide pre-pass).
//   - ForStmt bound `i < C` / `i <= C` where C resolves to a value
//     via literal / tracked singleton, including `X + 1` / `X - 1`
//     shapes (X literal or tracked singleton). In-loop max index:
//     `<` → C-1, `<=` → C.
//   - Per buffer of length L:
//     - max == L → ONE ITERATION TOO MANY (`i <= L` / `i < L + 1`);
//     - max == L - 2 with a literal `X - 1` bound shape (X == L) →
//       ONE ITERATION TOO FEW (`i < len - 1` misses the last
//       element; a bare `i < C` is NOT flagged — legitimate
//       partial fill).
//   - Bound-pattern only: fires even without a subscript use (a
//     loop over a declared buffer with `sum += i`).
//
// Partition: T-31/T-32 report subscript-level memory violations
// (hi >= len / lo < 0); T-38 reports the bound pattern itself
// (both directions, incl. memory-safe under-runs). A `i <= L` loop
// WITH a subscript fires T-31 (subscript loc) and T-38 (bound loc)
// — distinct classes, pinned in tests.
//
// v0 limitations: constant/singleton bounds; bare `i < C` partial
// fills indistinguishable from under-runs (shape rule); no While.
// Integrity 3 (constant-driven bound proof), CWE-193, impact
// Medium. "bound"/"offbyone" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class OffByOneChecker final : public analysis::Checker {
 public:
  OffByOneChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers