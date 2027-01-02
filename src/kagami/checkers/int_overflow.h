// src/kagami/checkers/int_overflow.h — KGM-INT-001 INTEGER_OVERFLOW.
//
// Signed + - * ++ -- and unary minus whose result can leave the type of the
// operation, judged on the operand bounds the path has evidence for. Unsigned
// wraparound is defined and not reported — unless the operand is data from
// outside the program or a value of rand(): those may be anything their type
// allows until a condition says otherwise (CWE-190, 191).

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class IntOverflowChecker final : public PathChecker {
 public:
  IntOverflowChecker();

  void onOperator(engine::Context& context, const engine::OperatorEvent& event) override;

  /// T-102: bounds checks whose own sum wraps (index_checks.h).
  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;
};

} // namespace kagami::checkers
