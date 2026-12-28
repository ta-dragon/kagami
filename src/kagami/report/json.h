// src/kagami/report/json.h — Report.JSON (T-56).
//
// Spec trace: docs/spec/04-interfaces.md §4;
// docs/spec/02-architecture.md §4.2/§6.5;
// docs/impl/0003 T-56 (depends T-49; shared model for T-57/T-58/T-63).
//
// v0 approach: a shared Report model + deterministic JSON array export:
//   - ReportOptions.minIntegrity accepts 1..4; other values are an error.
//     Defects below the threshold are counted in defectsFiltered and omitted;
//     accepted defects are counted in defectsReported. Empty function results
//     are retained as {"defects": []}, matching the T-03 driver contract.
//   - makeReport(vector<AnalysisResult>) copies the T-01 model, applies the
//     filter, and canonicalizes result/defect order by full JSON so input
//     order does not affect the emitted report. Identical JSON duplicates
//     remain indistinguishable; no dedup is performed.
//   - makeReport(Store) rebuilds the analysis results saved by saveSnapshot,
//     with the same defect content. snapshotId empty lists all snapshots.
//     Rows inserted without a function result form one flat result.
//   - reportToJson emits a JSON array of the existing resultToJson objects;
//     it adds no new envelope fields. An empty report is exactly "[]".
//   - saveReport creates parent directories and writes the JSON with
//     truncate/write, returning I/O errors; atomic rename lands later.
//   - The report/--min-integrity CLI wiring lands in T-60; later SARIF/HTML/
//     diff-aware tasks consume Report.results directly.

#pragma once

#include "backend/store.h"
#include "core/tu_status.h"

#include <cstddef>
#include <string>
#include <vector>

namespace kagami::report {

struct ReportOptions {
  int minIntegrity = 1;   ///< 1..4; invalid values produce Report.error
  std::string snapshotId; ///< empty = all snapshots for the Store overload
};

struct Report {
  std::vector<analysis::AnalysisResult> results; ///< canonical shared model
  size_t defectsReported = 0;
  size_t defectsFiltered = 0;
  std::vector<core::TuRecord> incompleteTus; ///< partial/failed TUs (T-75)
  std::string error;
};

/// Canonicalize a Report copy for JSON/SARIF/HTML report backends.
void canonicalizeReport(Report& report);

Report makeReport(const std::vector<analysis::AnalysisResult>& input,
                  const ReportOptions& options = {});

Report makeReport(backend::Store& store, const ReportOptions& options = {});

/// Emit the canonical JSON array; results without defects are not written. Each incomplete TU adds
/// one trailing row with empty "defects" plus "status" and "diagnostics" (the top level stays an
/// array of rows; a run with only complete TUs is unchanged). Returns
/// an empty string when Report.error is set.
std::string reportToJson(const Report& report);

/// Write reportToJson to path; parent directories are created as needed.
bool saveReport(const std::string& path, const Report& report, std::string& error);

} // namespace kagami::report
