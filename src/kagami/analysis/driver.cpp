// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2; impl 0003 T-03.

#include "analysis/driver.h"

#include "ir/ir_dump.h" // collectFunctions

namespace kagami::analysis {

DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry) {
  DriverResult out;

  std::vector<Checker*> checkers = registry.enabled();
  if (checkers.empty())
    return out; // nothing to run

  std::vector<ir::Node*> fns = ir::collectFunctions(tu);
  for (ir::Node* fn : fns) {
    if (!fn)
      continue;
    AnalysisResult r;
    r.function = fn->name;
    r.file = fn->loc.file;
    for (Checker* c : checkers) {
      for (Defect d : c->analyzeFunction(*fn))
        r.defects.push_back(std::move(d));
    }
    out.results.push_back(std::move(r));
    ++out.functionsAnalyzed;
  }
  return out;
}

} // namespace kagami::analysis
