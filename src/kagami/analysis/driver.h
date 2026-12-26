// src/kagami/analysis/driver.h — per-function analysis driver (v0).
//
// Spec trace: docs/spec/02-architecture.md §2 (TU-IR → Analyzer),
// docs/impl/0003 T-03.
//
// Walks the functions of a TU in declaration order and invokes every
// enabled checker on each function. Determinism: function order from the
// IR, checker order from the registry (registration order). Budget/
// checkLevel plumbing arrives with T-04.

#pragma once

#include "analysis/checker.h"
#include "analysis/defect.h"
#include "ir/ir.h"

#include <cstddef>
#include <vector>

namespace kagami::analysis {

struct DriverResult {
  std::vector<AnalysisResult> results; ///< one per analyzed function
  size_t functionsAnalyzed = 0;
};

/// Run all enabled checkers over every function of the TU.
/// Functions with no defects still produce an (empty) AnalysisResult.
DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry);

} // namespace kagami::analysis
