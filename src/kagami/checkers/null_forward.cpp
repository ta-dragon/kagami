// src/kagami/checkers/null_forward.cpp — KGM-NUL-001 implementation.

#include "checkers/null_forward.h"

#include "checkers/list_walk.h"

#include <string>

namespace kagami::checkers {

NullForwardChecker::NullForwardChecker()
    : PathChecker("KGM-NUL-001", "FORWARD_NULL", "null", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void NullForwardChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  if (context.incomplete() || context.nullness(event.pointer) != engine::Nullness::Null)
    return;
  engine::Context::Report r;
  r.defect = defect(476, "MEM03-C");
  r.defect.notes.push_back("pointer '" + event.name + "' is null at dereference");
  r.sink = event.node;
  r.eventKind = "deref";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

std::vector<analysis::AnalysisResult>
NullForwardChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                           analysis::AnalysisBudget& budget) {
  return listWalkDefects(tu, budget);
}

} // namespace kagami::checkers
