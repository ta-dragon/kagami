// src/kagami/checkers/backward_buffer_overflow.h — KGM-BUF-002 BACKWARD_BUFFER_OVERFLOW.
//
// A read or write that can start before the object. Same buffers and evidence
// as KGM-BUF-001 (path_values.h).

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class BackwardBufferOverflowChecker final : public PathChecker {
 public:
  BackwardBufferOverflowChecker();

  void onIndex(engine::Context& context, const engine::IndexEvent& event) override;
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
  void onCall(engine::Context& context, const engine::CallEvent& event) override;

  /// T-102: index -1 of an empty string, and indexes tested too late (index_checks.h).
  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;
};

} // namespace kagami::checkers
