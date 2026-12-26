// src/kagami/checkers/backward_buffer_overflow.h — KGM-BUF-002.
//
// Spec trace: docs/spec/03-checkers.md (buf category); docs/impl/0003
// T-32.
//
// v0 approach: T-31's forward index range machinery, backward
// direction:
//   - Buffer lengths: `int buf[N];` locals with constant arraySize.
//   - Index ranges: per-symbol IntRange (i = expr / i++ / i-- /
//     compound assigns; T-31 propagation).
//   - ForStmt: downward bounds `i >= C` / `i > C` (C a literal —
//     including unary minus — or tracked singleton). In-loop range
//     [C, initHi] (>=) / [C+1, initHi] (>). Exit: `i >= C` fails at
//     C-1, `i > C` at C.
//   - ArraySubscript buf[i] with a known-length base and index range
//     lo < 0 → BACKWARD_BUFFER_OVERFLOW at the subscript (before the
//     start). Dedup per (buffer, index) pair.
//
// Partition: T-31 reports hi >= length (past the end), T-32 reports
// lo < 0 (before the start) — a loop hitting both fires each checker
// once (pinned in tests).
//
// v0 limitations: same family as T-31 (constant/singleton bounds,
// +-1 steps, no while, no break/continue refinement, no globals).
// Integrity 3, CWE-787, impact High. "assign"/"bound"/"overflow"
// events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class BackwardBufferOverflowChecker final : public analysis::Checker {
 public:
  BackwardBufferOverflowChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers