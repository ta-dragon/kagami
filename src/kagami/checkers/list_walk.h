// src/kagami/checkers/list_walk.h — a walk that leaves a list (FORWARD_NULL,
// T-104):
//
//     if (!c) return 0;
//     while (c->kind == WRAPPER) c = c->super;
//
// The head is tested, so the type allows null; the element stepped to is read
// by the loop condition without that test. Only the text shows it: what
// `c->super` holds is unknown to the path engine.

#pragma once

#include "analysis/checker.h"

#include <vector>

namespace kagami::checkers {

std::vector<analysis::AnalysisResult> listWalkDefects(const ir::TranslationUnit& tu,
                                                      analysis::AnalysisBudget& budget);

} // namespace kagami::checkers
