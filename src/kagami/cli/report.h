// src/kagami/cli/report.h — report / snapshot / diff CLI (T-60).
//
// Spec trace: docs/spec/04-interfaces.md §1.4/§1.5/§1.6/§1.7/§8;
// docs/impl/0003 T-60 (depends T-51,T-56).
//
// v0 approach: Store-backed command cores plus thin executable dispatch:
//   - report uses report::makeReport(Store&, ReportOptions) for one snapshot
//     (empty or "latest" = the newest analyzed one) with the min-integrity 1..4
//     filter. format=json/html/sarif writes through T-56/T-57/T-58; csv/junit
//     and the default report directory layout land later.
//   - ReportCliOptions.out empty means return text in ReportCliResult.output
//     for stdout; nonempty means an exact output file and reportPath on success.
//   - snapshot list/show support deterministic table output and --json;
//     snapshot delete removes defect/snapshot rows transactionally; snapshot
//     export writes the T-56 flat Store subset. Snapshot GC and rich metadata
//     remain later.
//   - diff accepts BASE...TARGET, BASE..TARGET, BASE->TARGET or the UTF-8
//     ellipsis and calls backend::compareSnapshots. table/json are v0; the
//     JSON object has fixed added/fixed/unchanged/unknown arrays. "latest" is
//     accepted wherever a snapshot id is.
//   - Exit codes follow spec 04 §8: 0 success, 2 Store/compare/I/O error,
//     3 usage/configuration error or unknown snapshot id. Defects alone never change the exit code;
//     quality-gate evaluation remains T-62.

#pragma once

#include "backend/snapshot.h"
#include "backend/store.h"

#include <cstddef>
#include <string>
#include <vector>

namespace kagami::cli {

struct ReportCliOptions {
  std::string snapshotId;      ///< empty or "latest" = newest analyzed snapshot
  std::string format = "html"; ///< json | html | sarif (v0)
  std::string out;             ///< empty = stdout, nonempty = exact report path
  int minIntegrity = 1;        ///< valid values are 1..4
};

struct ReportCliResult {
  int exitCode = 0;
  size_t defectsReported = 0;
  size_t defectsFiltered = 0;
  std::string output;     ///< report text for stdout when out is empty
  std::string reportPath; ///< nonempty only after a successful file save
  std::string error;
};

ReportCliResult report(backend::Store& store, const ReportCliOptions& options);

struct SnapshotCliOptions {
  std::string command; ///< list | show | delete | export
  std::string id;
  std::vector<std::string> ids; ///< delete: one or more snapshot ids
  size_t limit = 0;             ///< list: 0 = unlimited, N = first N rows
  std::string out;              ///< export: exact JSON output path
  bool json = false;            ///< list/show: deterministic JSON instead of table
};

struct SnapshotCliResult {
  int exitCode = 0;
  std::string output;     ///< table/JSON text for list/show/delete
  std::string reportPath; ///< export: nonempty only after a successful save
  std::string error;
};

SnapshotCliResult snapshot(backend::Store& store, const SnapshotCliOptions& options);

struct DiffCliOptions {
  std::string base;
  std::string target;
  std::string format = "table"; ///< table | json (v0)
  std::string out;              ///< empty = stdout, nonempty = exact output path
};

struct DiffCliResult {
  int exitCode = 0;
  std::string output;  ///< table/JSON text for stdout when out is empty
  std::string outPath; ///< nonempty only after a successful file save
  std::string error;
};

DiffCliResult diff(backend::Store& store, const DiffCliOptions& options);

} // namespace kagami::cli
