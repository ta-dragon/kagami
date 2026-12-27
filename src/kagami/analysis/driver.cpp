// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2, §7.2; impl 0003 T-03/T-04/T-67.
// T-67: optional whole-TU lint results are merged after the per-function walk.
// T-68: styleOnly filters to EngineKind::Lint before the per-function walk.

#include "analysis/driver.h"

#include "ir/ir_dump.h" // collectFunctions

namespace kagami::analysis {

DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options) {
  DriverResult out;

  const auto enabled = registry.enabled();
  std::vector<Checker*> checkers;
  for (Checker* c : enabled) {
    // T-68 style-only is the lint/AST pass: symbolic/dataflow/taint checkers
    // are filtered out before budget derivation, preserving registry order.
    if (!options.styleOnly || c->meta().engine == EngineKind::Lint)
      checkers.push_back(c);
  }
  if (checkers.empty())
    return out; // nothing to run

  AnalysisBudget budget = options.budget;
  if (budget.steps == 0)
    budget = budgetForLevel(options.level);

  std::vector<ir::Node*> fns = ir::collectFunctions(tu);

  // TU-level lint/reachability passes run once per TU, independently of the
  // per-function symbolic budget. Existing checkers use the default empty hook.
  std::vector<AnalysisResult> tuResults;
  for (Checker* c : checkers) {
    auto results = c->analyzeTranslationUnit(tu, budget);
    for (AnalysisResult& result : results) {
      if (!result.defects.empty())
        tuResults.push_back(std::move(result));
    }
  }

  for (ir::Node* fn : fns) {
    if (!fn)
      continue;
    AnalysisResult r;
    r.function = fn->name;
    r.file = fn->loc.file;
    for (Checker* c : checkers) {
      for (Defect d : c->analyzeFunction(*fn, budget))
        r.defects.push_back(std::move(d));
    }
    out.results.push_back(std::move(r));
    ++out.functionsAnalyzed;
    if (budget.exhausted()) {
      out.budgetExhausted = true;
      break; // partial results (spec 02 §7.2)
    }
  }

  // Merge whole-TU results into the matching per-function rows. If the budget
  // stopped before that function, preserve the TU-only row instead of dropping
  // the style finding. Checker registration order makes unmatched rows deterministic.
  for (AnalysisResult& tuResult : tuResults) {
    bool merged = false;
    for (AnalysisResult& result : out.results) {
      if (result.function != tuResult.function)
        continue;
      for (Defect& defect : tuResult.defects)
        result.defects.push_back(std::move(defect));
      merged = true;
      break;
    }
    if (!merged)
      out.results.push_back(std::move(tuResult));
  }
  return out;
}

} // namespace kagami::analysis
