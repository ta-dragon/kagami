// src/kagami/checkers/null_forward.h — KGM-NUL-001 FORWARD_NULL.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// A dereference of a pointer that is null on the path reaching it: assigned
// null, or found null by a check. A result that merely may be null (malloc)
// or an unconstrained parameter is not evidence. A null that replaced a valid
// pointer is also reported by DEREF_AFTER_NULL.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class NullForwardChecker final : public PathChecker {
 public:
  NullForwardChecker();
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
  /// The walks that leave a list (list_walk.h).
  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;
};

} // namespace kagami::checkers
