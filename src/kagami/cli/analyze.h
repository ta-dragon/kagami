// src/kagami/cli/analyze.h — kagami analyze CLI (T-59/T-62/T-63/T-68).
//
// Spec trace: docs/spec/04-interfaces.md §1.3/§7/§8;
// docs/spec/02-architecture.md §7.6;
// docs/impl/0003 T-59/T-62/T-63 (depends T-43,T-49; consumes T-55 aggregation).
//
// v0 approach: a thin, testable CLI core plus the executable dispatcher:
//   - AnalyzeOptions.dir is the T-43 scan root and AnalyzeOptions.out is the
//     exact report file. format is json, html or sarif; minIntegrity is
//     forwarded to ReportOptions (only 1..4 is valid).
//   - analyzeDir runs T-55 parallelAnalyzeDir with an isolated DriverOptions,
//     converts the canonical AnalysisResult vector through makeReport, and
//     saves through the selected report backend. No Store snapshot/report CLI
//     is added yet (that is T-60); the in-memory Report retains full results.
//   - T-83: with AnalyzeOptions.db set, the unfiltered result is saved as one
//     snapshot (cli/database.h) before the report is written; `out` is then
//     optional, and a failed save is exit 2.
//   - T-62 adds GateOptions/evaluateGate and ciRecipe. The v0 gate evaluates
//     the whole canonical report (defects/High/integrity>=3 limits); baseline
//     new-defect and pack-compliance policies land later. Gate failure is
//     exit code 1 after a successful report save; analysis errors remain 2.
//   - T-63 applies explicit inclusive line/function hunks after the T-56
//     integrity filter and before the T-62 gate. The original integrity-filter
//     count is retained; diff-aware removals are returned separately. Git ref
//     resolution and automatic hunk discovery land later.
//   - jobs=1 is the deterministic test/default v0 path; 0/N are forwarded to
//     ParallelOptions for the existing T-55 worker-pool semantics.
//   - registerDefaultCheckers installs the 23 defect checkers plus the T-67
//     unusedVariable/unusedFunction lint pair (25 total) in a fixed order so
//     the real kagami executable can analyze a fixture dir in scan mode.

#pragma once

#include "analysis/checker.h"
#include "core/tu_status.h"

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
  bool allowPartial = false;     ///< T-75 --allow-partial: judge despite incomplete TUs
};

struct GateResult {
  /// 0 = pass/unset, 1 = gate failure, 2 = report error or inconclusive, 3 = bad options
  int exitCode = 0;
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

/// T-63 explicit diff hunk (spec 02 §7.6). Line ranges are inclusive and
/// 1-based; function hunks carry a function name instead of a line range.
struct DiffHunk {
  std::string file;
  std::string function; ///< function-scope context; empty for line hunks
  int startLine = 0;
  int endLine = 0;
};

/// Diff-aware options. analyzeDir resolves a ref without explicit hunks through
/// git diff (T-75); filterDiffAware itself only applies hunks. Empty ref/hunks/functionScope is a
/// no-op, preserving the T-59 report. Function scope requires named hunks.
struct DiffAwareOptions {
  std::string ref;
  std::vector<DiffHunk> hunks;
  bool functionScope = false;
  bool resolved = false; ///< hunks came from git: an empty list filters everything
};

struct DiffAwareResult {
  int exitCode = 0;           ///< 0 = success/no-op, 2 = Report error, 3 = invalid diff options
  size_t defectsFiltered = 0; ///< defects removed by the diff-aware filter
  std::string output;         ///< deterministic diff-aware summary
  std::string error;
};

DiffAwareResult validateDiffAware(const DiffAwareOptions& options);
DiffAwareResult filterDiffAware(kagami::report::Report& report, const DiffAwareOptions& options);

struct AnalyzeOptions {
  std::string dir;             ///< T-43 scan root (or captured)
  std::string captured;        ///< T-82: captured snapshot id or "latest-captured"
  std::string capturedDb;      ///< database that holds `captured`
  std::string out;             ///< exact report path; optional when db is set
  std::string db;              ///< database to store the snapshot in; empty = none
  std::string snapshotId;      ///< new snapshot id; empty = generated
  std::string format = "json"; ///< json | html | sarif
  int minIntegrity = 1;        ///< ReportOptions filter; valid range is 1..4
  unsigned jobs = 1;           ///< 1 = sequential test/default, 0/N = T-55 workers
  bool styleOnly = false;      ///< T-68 lint/style-only pass; forwarded to DriverOptions
  bool systemHeaders = false;  ///< T-81 also analyze system headers
  /// T-81: ECMAScript regex; header defects are reported only when their
  /// project-relative path contains a match. Empty = all project headers.
  std::string headerFilter;
  std::vector<std::string> extensions; ///< empty → T-43 default TU set
  std::vector<std::string> clangArgs;  ///< forwarded to each frontend parse
  /// T-95: configuration files naming allocators and the like (--models).
  std::vector<std::string> models;
  std::string engineLog;      ///< T-106: file for what the engine could not decide; empty = none
  GateOptions gate;           ///< T-62 whole-report gate; all -1 = unset
  DiffAwareOptions diffAware; ///< T-63 explicit v0 hunks; empty = no filter
};

struct AnalyzeResult {
  int exitCode = 0; ///< spec 04 §8: 0 = gate pass/unset, 1 = gate failure,
                    ///< 2 = analysis/I/O error, 3 = usage/configuration error
  size_t functionsAnalyzed = 0;
  size_t defectsReported = 0;
  size_t defectsFiltered = 0;
  bool budgetExhausted = false;
  std::vector<std::string> truncatedFunctions; ///< exploration cut by a limit
  std::string reportPath;                      ///< nonempty only after a successful report save
  std::string snapshotId;                      ///< nonempty only after the snapshot was stored
  bool completed = false;                      ///< analysis, storing and report all succeeded
  std::string error;
  std::string gateOutput; ///< T-62 deterministic gate table; empty when no gate is set
  size_t gateReportedDefects = 0;
  size_t gateHighDefects = 0;
  size_t gateIntegrity3Defects = 0;
  size_t defectsDiffFiltered = 0;            ///< T-63 defects removed by the diff-aware filter
  std::string diffOutput;                    ///< deterministic diff-aware summary; empty for no-op
  std::vector<core::TuRecord> incompleteTus; ///< partial/failed TUs (T-75)
  std::string tuOutput;                      ///< one block per incomplete TU
  std::string notes; ///< T-82: ignored compiler options, sources changed since capture
};

AnalyzeResult analyzeDir(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry);

/// Register all implemented checkers in deterministic order; false on a
/// duplicate/empty id or another registry insertion failure.
bool registerDefaultCheckers(analysis::CheckerRegistry& registry);

} // namespace kagami::cli
