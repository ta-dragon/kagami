// src/kagami/analysis/budget.h — check level + step budget.
//
// Spec trace: docs/spec/02-architecture.md §7.2 (memory/time budget),
// §7.5 (check level profiles), docs/impl/0003 T-04.
//
// The budget is a shared step counter: checkers/executor consume steps as
// they work; the driver stops scheduling further functions once exhausted.
// Its own header (not driver.h) so checker.h can reference it without a
// cycle.

#pragma once

#include <cstddef>
#include <string>

namespace kagami::analysis {

/// Engine budget profile (spec 02 §7.5).
enum class CheckLevel { Fast, Normal, Deep };

std::string levelToString(CheckLevel l);

/// Step budget shared by the driver, checkers and (later) the executor.
/// `steps == 0` means unlimited (never exhausted).
struct AnalysisBudget {
  size_t steps = 0;     ///< limit
  size_t stepsUsed = 0; ///< consumed so far

  bool exhausted() const { return steps > 0 && stepsUsed >= steps; }
  void consume(size_t n = 1) { stepsUsed += n; }
};

/// Default budget for a check level (spec 02 §7.5 table; the "paths"
/// column of the spec maps to executor steps).
AnalysisBudget budgetForLevel(CheckLevel level);

} // namespace kagami::analysis
