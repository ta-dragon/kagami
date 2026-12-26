// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2, §7.2; impl 0003 T-03/T-04.

#include "analysis/driver.h"

#include "ir/ir_dump.h" // collectFunctions

namespace kagami::analysis {

DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options) {
  DriverResult out;

  std::vector<Checker*> checkers = registry.enabled();
  if (checkers.empty())
    return out; // nothing to run

  AnalysisBudget budget = options.budget;
  if (budget.steps == 0)
    budget = budgetForLevel(options.level);

  std::vector<ir::Node*> fns = ir::collectFunctions(tu);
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
  return out;
}

} // namespace kagami::analysis
