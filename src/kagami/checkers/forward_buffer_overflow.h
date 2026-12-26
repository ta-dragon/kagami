// src/kagami/checkers/forward_buffer_overflow.h — KGM-BUF-001.
//
// Spec trace: docs/spec/03-checkers.md (buf category); docs/impl/0003
// T-31.
//
// v0 approach: forward index range analysis (statement-order walk on
// top of the T-18/T-19 interval lattice):
//   - Buffer lengths: `int buf[N];` local arrays with a constant
//     arraySize → length map.
//   - Index ranges: per-int-symbol IntRange; `i = 0` / `i = expr` /
//     `i++` / `i--` / compound assigns propagate through rangeAdd /
//     rangeSub / rangeBinaryOp.
//   - ForStmt [init, cond, inc, body]: bound extracted from
//     `i < C` / `i <= C` (C a literal or tracked singleton). In-loop
//     range: `<` → [lo, C-1], `<=` → [lo, C] — the `i<n` vs `i<=n`
//     pair this task is named for. Exit range: `<` → [C, C],
//     `<=` → [C+1, C+1] (saturating).
//   - ArraySubscript `buf[i]` with a known-length base and a known
//     index range whose hi >= length → FORWARD_BUFFER_OVERFLOW at
//     the subscript site (one past the end). First defect per
//     (buffer, index) pair (dedup).
//
// v0 limitations (documented): constant/singleton bounds only (a
// parameter bound is untracked); increments assumed ±1 (i += 2 is
// imprecise); while loops not handled; break/continue do not refine
// exit ranges; globals not tracked (function-scope maps). Integrity
// 3 (constant-driven ranges), CWE-787, impact High. "assign"/"bound"/
// "overflow" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class ForwardBufferOverflowChecker final : public analysis::Checker {
 public:
  ForwardBufferOverflowChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers