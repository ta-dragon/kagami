// src/kagami/checkers/dead_code.h — KGM-LOG-001 DEAD_CODE.
//
// Spec trace: docs/spec/03-checkers.md (log category); docs/impl/0003
// T-33.
//
// v0 approach: CFG reachability only (T-09 machinery — no symbolic
// execution):
//   - buildCfg(function) + buildReachability → unreachable block ids
//     (ascending).
//   - Every unreachable block WITH statements → one DEAD_CODE defect
//     at the block's start location. Catches statements after a
//     return, after a goto (the CFG builder terminates a block at a
//     goto — forward gotos included, T-33 fix), and after an
//     if/else whose branches all return.
//   - Empty unreachable blocks (merge blocks with no statements) are
//     skipped — nothing to report.
//
// Block granularity (per the task): one defect per unreachable
// block, statement-level granularity lands with the statement-level
// reachability upgrade. Integrity 3 (CFG proof), CWE-561, impact
// Low. "dead" events (symbol = block label).

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class DeadCodeChecker final : public analysis::Checker {
 public:
  DeadCodeChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers