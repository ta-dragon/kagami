// src/kagami/analysis/budget.cpp — check level strings + default budgets.
//
// Spec trace: 02-architecture §7.5; impl 0003 T-04.

#include "analysis/budget.h"

namespace kagami::analysis {

std::string levelToString(CheckLevel l) {
  switch (l) {
  case CheckLevel::Fast:
    return "fast";
  case CheckLevel::Deep:
    return "deep";
  case CheckLevel::Normal:
    break;
  }
  return "normal";
}

AnalysisBudget budgetForLevel(CheckLevel level) {
  AnalysisBudget b;
  switch (level) {
  case CheckLevel::Fast:
    b.steps = 1000; ///< lint + single pass, minimal exploration
    break;
  case CheckLevel::Deep:
    b.steps = 1000000; ///< wide exploration
    break;
  case CheckLevel::Normal:
    b.steps = 100000; ///< spec 02 §7.5: 100k paths
    break;
  }
  return b;
}

} // namespace kagami::analysis
