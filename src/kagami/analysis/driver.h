// src/kagami/analysis/driver.h — per-function analysis driver (v0).
//
// Spec trace: docs/spec/02-architecture.md §2 (TU-IR → Analyzer),
// §7.2/§7.5 (budget + check level), docs/impl/0003 T-03/T-04.
//
// Walks the functions of a TU in declaration order and invokes every
// enabled checker on each function. Determinism: function order from the
// IR, checker order from the registry (registration order). Stops after
// the current function once the step budget is exhausted (partial
// results, spec 02 §7.2).
//
// T-67 adds an optional whole-TU hook for lint/reachability checkers. It runs
// once per TU without consuming the symbolic budget; nonempty AnalysisResult
// rows are merged into the matching per-function result, or appended when the
// budget stopped before that function. Existing checkers keep the default
// empty hook and their original behavior.
//
// T-68 styleOnly selects only EngineKind::Lint checkers before the per-function
// walk. Full analysis (styleOnly=false) retains every enabled checker; the
// style-only path performs no symbolic/dataflow/taint checker work.

#pragma once

#include "analysis/budget.h"
#include "analysis/checker.h"
#include "analysis/defect.h"
#include "engine/path_engine.h"
#include "ir/ir.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace kagami::engine {
class LinkIndex;
struct UserModels;
} // namespace kagami::engine

namespace kagami::analysis {

struct DriverResult {
  std::vector<AnalysisResult> results; ///< one per analyzed function
  size_t functionsAnalyzed = 0;        ///< functions with a body (no prototypes)
  bool budgetExhausted = false;        ///< stopped early on budget
  /// Functions whose exploration was cut by a limit: results may be missing.
  std::vector<std::string> truncatedFunctions;
};

/// T-106: follows the exploration of every function and reports nothing.
class FunctionObserver : public engine::Hooks {
 public:
  /// After the last run of `fn`. `run` is null when it was not explored.
  virtual void finish(const ir::Node& fn, const engine::RunResult* run, bool incomplete) = 0;
};
/// One observer per unit.
using ObserverFactory = std::function<std::unique_ptr<FunctionObserver>()>;

/// Driver options (T-04). An empty budget (steps == 0) is derived from the
/// level via budgetForLevel.
struct DriverOptions {
  CheckLevel level = CheckLevel::Normal;
  AnalysisBudget budget;
  bool styleOnly = false; ///< T-68: run only EngineKind::Lint checkers
  /// Base of Defect::definitionFile. Empty: the directory of the TU file.
  std::string projectRoot;
  /// T-81: also analyze (and report in) system headers.
  bool systemHeaders = false;
  /// T-89: what the other units of the analysis offer; `unit` is this one.
  const engine::LinkIndex* link = nullptr;
  size_t unit = 0;
  /// T-95: what a configuration says about functions without a body.
  const engine::UserModels* models = nullptr;
  ObserverFactory observer; ///< T-106; empty = none
};

/// Functions whose IR may lack statements: those with a compile error inside,
/// or all of them when an error lies outside every function (missing header).
std::set<const ir::Node*> incompleteFunctions(const ir::TranslationUnit& tu,
                                              const std::vector<ir::Node*>& fns);

/// Run all enabled checkers over every function of the TU. Each defect gets
/// its fingerprint inputs (definitionFile, functionSignature, sinkAnchor) and
/// its events are reduced to the causal ones: those about the symbols of the
/// sink expression, in execution order, up to the sink.
/// Functions with no defects still produce an (empty) AnalysisResult; bodiless
/// declarations and (unless options.systemHeaders) system headers do not.
DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options = {});

} // namespace kagami::analysis
