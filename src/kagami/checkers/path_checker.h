// src/kagami/checkers/path_checker.h — base of the checkers that run on the
// path engine. A checker holds no state of its own: it looks at the state of
// the current path in a hook and reports.

#pragma once

#include "analysis/checker.h"
#include "engine/path_engine.h"

#include <string>

namespace kagami::checkers {

class PathChecker : public analysis::Checker, public engine::Hooks {
 public:
  const analysis::CheckerMeta& meta() const override { return meta_; }
  engine::Hooks* pathHooks() override { return this; }

  /// One engine run for this checker alone. The driver shares a run between
  /// all path checkers instead (pathHooks).
  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) final;

 protected:
  PathChecker(const char* id, const char* name, const char* category, analysis::EngineKind engine,
              int integrity, analysis::Impact impact);

  /// A defect of this checker with its default integrity and impact.
  analysis::Defect defect(int cwe, const char* cert = nullptr) const;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers
