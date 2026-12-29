// src/kagami/backend/snapshot.h — Backend.Snapshot (T-51).
//
// Spec trace: docs/spec/02-architecture.md §6.4;
// docs/impl/0003 T-51 (depends T-49).
//
// Snapshot management on top of backend::Store:
//   - createSnapshot / saveSnapshot write in one transaction; any failure
//     rolls back. Empty first/last snapshot ids get the new snapshot id.
//   - saveSnapshot stores a whole analysis (functions, defects with location,
//     events and notes, compilation units with status and diagnostics). The
//     fingerprints must already be assigned (backend::assignFingerprints).
//     First snapshot, occurrence count and triage state are carried over from
//     the earlier occurrences of each issue.
//   - compareSnapshots is a multiset difference by fingerprint, in
//     fingerprint order; empty fingerprints are ignored. Snapshots written
//     with different fingerprint schemes are refused. A base-only defect whose
//     translation unit (for a header: any including unit) is not complete in
//     the target is "unknown", never "fixed".

#pragma once

#include <string>
#include <vector>

#include "backend/store.h"

namespace kagami::backend {

struct SnapshotDiff {
  std::vector<DefectRecord> added;     ///< target-only fingerprints, sorted
  std::vector<DefectRecord> fixed;     ///< base-only fingerprints, sorted
  std::vector<DefectRecord> unchanged; ///< in both (target rows), sorted
  std::vector<DefectRecord> unknown;   ///< base-only, but not analyzed completely
  std::string error;
};

/// Create a snapshot and its defect rows atomically.
bool createSnapshot(Store& store, const SnapshotRecord& snapshot,
                    const std::vector<DefectRecord>& defects);

/// T-82: analyze a captured snapshot in place, in one transaction. Its units
/// are replaced by `units`, and it becomes the newest snapshot. Fails when it
/// is not (or no longer) captured-only.
bool fillSnapshot(Store& store, const SnapshotRecord& snapshot,
                  const std::vector<analysis::AnalysisResult>& results,
                  const std::vector<CompilationUnitRecord>& units);

/// Store the result of one analysis as a snapshot, atomically.
bool saveSnapshot(Store& store, const SnapshotRecord& snapshot,
                  const std::vector<analysis::AnalysisResult>& results,
                  const std::vector<CompilationUnitRecord>& units = {});

/// Compare two snapshots by stable defect fingerprint.
SnapshotDiff compareSnapshots(Store& store, const std::string& baseSnapshot,
                              const std::string& targetSnapshot);

} // namespace kagami::backend
