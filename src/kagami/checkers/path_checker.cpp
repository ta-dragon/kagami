// src/kagami/checkers/path_checker.cpp

#include "checkers/path_checker.h"

#include "midend/cfg.h"

namespace kagami::checkers {

PathChecker::PathChecker(const char* id, const char* name, const char* category,
                         analysis::EngineKind engine, int integrity, analysis::Impact impact) {
  meta_.id = id;
  meta_.name = name;
  meta_.kind = analysis::CheckerKind::Defect;
  meta_.category = category;
  meta_.engine = engine;
  meta_.integrity = integrity;
  meta_.impact = impact;
  meta_.defaultEnabled = true;
}

std::vector<analysis::Defect> PathChecker::analyzeFunction(const ir::Node& fn,
                                                           analysis::AnalysisBudget& budget) {
  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn));
  if (!cfg)
    return {};
  engine::RunOptions options;
  options.budget = &budget;
  engine::RunResult result = engine::run(*cfg, fn, {this}, options);
  return std::move(result.defects.front());
}

analysis::Defect PathChecker::defect(int cwe, const char* cert) const {
  analysis::Defect d;
  d.checker.id = meta_.id;
  d.checker.name = meta_.name;
  d.taxonomy.cwe = {cwe};
  if (cert)
    d.taxonomy.standards = {{"CERT", {cert}}};
  d.integrity = meta_.integrity;
  d.impact = meta_.impact;
  return d;
}

} // namespace kagami::checkers
