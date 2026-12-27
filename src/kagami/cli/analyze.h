// src/kagami/cli/analyze.h — kagami analyze CLI (T-59).
//
// Spec trace: docs/spec/04-interfaces.md §1.3/§8;
// docs/impl/0003 T-59 (depends T-43,T-49; consumes T-55 aggregation).
//
// v0 approach: a thin, testable CLI core plus the executable dispatcher:
//   - AnalyzeOptions.dir is the T-43 scan root and AnalyzeOptions.out is the
//     exact report file. format is json, html or sarif; minIntegrity is
//     forwarded to ReportOptions (only 1..4 is valid).
//   - analyzeDir runs T-55 parallelAnalyzeDir with an isolated DriverOptions,
//     converts the canonical AnalysisResult vector through makeReport, and
//     saves through the selected report backend. No Store snapshot/report CLI
//     is added yet (that is T-60); the in-memory Report retains full results.
//   - Exit codes follow spec 04 §8: 0 = analysis/report success (gate is later),
//     2 = scan/parse/aggregation/report I/O error, 3 = usage/configuration
//     error. Per-TU errors produce a saved partial report and exit code 2.
//   - jobs=1 is the deterministic test/default v0 path; 0/N are forwarded to
//     ParallelOptions for the existing T-55 worker-pool semantics.
//   - registerDefaultCheckers installs the 23 implemented defect checkers in
//     a fixed order so the real kagami executable can analyze a fixture dir.

#pragma once

#include "analysis/checker.h"

#include <cstddef>
#include <string>
#include <vector>

namespace kagami::cli {

struct AnalyzeOptions {
  std::string dir;                     ///< required T-43 scan root
  std::string out;                     ///< required exact report output path
  std::string format = "json";         ///< json | html | sarif
  int minIntegrity = 1;                ///< ReportOptions filter; valid range is 1..4
  unsigned jobs = 1;                   ///< 1 = sequential test/default, 0/N = T-55 workers
  std::vector<std::string> extensions; ///< empty → T-43 default TU set
  std::vector<std::string> clangArgs;  ///< forwarded to each frontend parse
};

struct AnalyzeResult {
  int exitCode = 0; ///< spec 04 §8: 0 success, 2 analysis/I/O error, 3 usage
  size_t functionsAnalyzed = 0;
  size_t defectsReported = 0;
  size_t defectsFiltered = 0;
  bool budgetExhausted = false;
  std::string reportPath; ///< nonempty only after a successful report save
  std::string error;
};

AnalyzeResult analyzeDir(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry);

/// Register all implemented checkers in deterministic order; false on a
/// duplicate/empty id or another registry insertion failure.
bool registerDefaultCheckers(analysis::CheckerRegistry& registry);

} // namespace kagami::cli
