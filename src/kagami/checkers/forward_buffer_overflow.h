// src/kagami/checkers/forward_buffer_overflow.h — KGM-BUF-001 FORWARD_BUFFER_OVERFLOW.
//
// A read or write that can end past the object: subscripts, `*(p + n)` and
// library calls with a known count, on arrays, string literals and heap blocks
// of known size. The index or offset needs evidence (a constant or a
// condition); see path_values.h.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class ForwardBufferOverflowChecker final : public PathChecker {
 public:
  ForwardBufferOverflowChecker();

  void onIndex(engine::Context& context, const engine::IndexEvent& event) override;
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
  void onCall(engine::Context& context, const engine::CallEvent& event) override;

  /// T-96: accesses past what the function itself checked (checked_bytes.h).
  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;
};

} // namespace kagami::checkers
