// src/kagami/checkers/backward_buffer_overflow.cpp — KGM-BUF-002 implementation.

#include "checkers/backward_buffer_overflow.h"

#include "checkers/index_checks.h"

#include "checkers/buffer_access.h"

namespace kagami::checkers {

BackwardBufferOverflowChecker::BackwardBufferOverflowChecker()
    : PathChecker("KGM-BUF-002", "BACKWARD_BUFFER_OVERFLOW", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

namespace {

template <class Event>
void reportOne(engine::Context& context, const Event& event, const analysis::Defect& base) {
  const auto f = bufferFinding(context, event);
  if (f && f->kind == BufferFinding::Kind::Before)
    reportBufferFinding(context, *f, base, "overflow");
}

} // namespace

void BackwardBufferOverflowChecker::onIndex(engine::Context& context,
                                            const engine::IndexEvent& event) {
  reportOne(context, event, defect(787));
}

void BackwardBufferOverflowChecker::onDeref(engine::Context& context,
                                            const engine::DerefEvent& event) {
  reportOne(context, event, defect(787));
}

void BackwardBufferOverflowChecker::onCall(engine::Context& context,
                                           const engine::CallEvent& event) {
  reportOne(context, event, defect(787));
}

std::vector<analysis::AnalysisResult>
BackwardBufferOverflowChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                                      analysis::AnalysisBudget&) {
  return indexMistakes(tu, IndexRule::Before, defect(787));
}

} // namespace kagami::checkers
