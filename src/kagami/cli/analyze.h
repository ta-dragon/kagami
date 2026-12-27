// src/kagami/cli/analyze.h — kagami analyze CLI (T-59/T-62).
//
// Spec trace: docs/spec/04-interfaces.md §1.3/§7/§8;
// docs/impl/0003 T-59/T-62 (depends T-43,T-49; consumes T-55 aggregation).
//
// v0 approach: a thin, testable CLI core plus the executable dispatcher:
//   - AnalyzeOptions.dir is the T-43 scan root and AnalyzeOptions.out is the
//     exact report file. format is json, html or sarif; minIntegrity is
//     forwarded to ReportOptions (only 1..4 is valid).
//   - analyzeDir runs T-55 parallelAnalyzeDir with an isolated DriverOptions,
//     converts the canonical AnalysisResult vector through makeReport, and
//     saves through the selected report backend. No Store snapshot/report CLI
//     is added yet (that is T-60); the in-memory Report retains full results.
//   - T-62 adds GateOptions/evaluateGate and ciRecipe. The v0 gate evaluates
//     the whole canonical report (defects/High/integrity>=3 limits); baseline
//     new-defect and pack-compliance policies land later. Gate failure is
//     exit code 1 after a successful report save; analysis errors remain 2.
//   - jobs=1 is the deterministic test/default v0 path; 0/N are forwarded to
//     ParallelOptions for the existing T-55 worker-pool semantics.
//   - registerDefaultCheckers installs the 23 implemented defect checkers in
//     a fixed order so the real kagami executable can analyze a fixture dir.

#pragma once

#include "analysis/checker.h"

#include <cstddef>
#include <string>
#include <vector>

namespace kagami::report {
struct Report;
}

namespace kagami::cli {

/// T-62 whole-report gate subset (spec 04 §7/§8). -1 = unset; N >= 0 is the
/// allowed count. Baseline/new-defect and pack-compliance gates land later.
struct GateOptions {
  int maxDefects = -1;           ///< whole-report reported-defect limit
  int maxHighDefects = -1;       ///< whole-report High-impact defect limit
  int maxIntegrity3Defects = -1; ///< whole-report integrity>=3 defect limit
};

struct GateResult {
  int exitCode = 0; ///< 0 = pass/unset, 1 = gate failure, 2 = report error, 3 = bad options
  size_t reportedDefects = 0;
  size_t highDefects = 0;
  size_t integrity3Defects = 0;
  std::string output; ///< deterministic gate pass/fail table
  std::string error;
};

/// Evaluate a canonical T-56 Report without changing it. Violations are
/// emitted in defects, High, integrity3 order; no gate means no evaluation.
GateResult evaluateGate(const kagami::report::Report& report, const GateOptions& options);

struct CiResult {
  int exitCode = 0;
  std::string output;
  std::string error;
};

/// Deterministic v0 CI recipe text for github|jenkins|azure|gitlab.
CiResult ciRecipe(const std::string& name);

struct AnalyzeOptions {
  std::string dir;                     ///< required T-43 scan root
  std::string out;                     ///< required exact report output path
  std::string format = "json";         ///< json | html | sarif
  int minIntegrity = 1;                ///< ReportOptions filter; valid range is 1..4
  unsigned jobs = 1;                   ///< 1 = sequential test/default, 0/N = T-55 workers
  std::vector<std::string> extensions; ///< empty → T-43 default TU set
  std::vector<std::string> clangArgs;  ///< forwarded to each frontend parse
  GateOptions gate;                    ///< T-62 whole-report gate; all -1 = unset
};

struct AnalyzeResult {
  int exitCode = 0; ///< spec 04 §8: 0 = gate pass/unset, 1 = gate failure,
                    ///< 2 = analysis/I/O error, 3 = usage/configuration error
  size_t functionsAnalyzed = 0;
  size_t defectsReported = 0;
  size_t defectsFiltered = 0;
  bool budgetExhausted = false;
  std::string reportPath; ///< nonempty only after a successful report save
  std::string error;
  std::string gateOutput; ///< T-62 deterministic gate table; empty when no gate is set
  size_t gateReportedDefects = 0;
  size_t gateHighDefects = 0;
  size_t gateIntegrity3Defects = 0;
};

AnalyzeResult analyzeDir(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry);

/// Register all implemented checkers in deterministic order; false on a
/// duplicate/empty id or another registry insertion failure.
bool registerDefaultCheckers(analysis::CheckerRegistry& registry);

} // namespace kagami::cli
