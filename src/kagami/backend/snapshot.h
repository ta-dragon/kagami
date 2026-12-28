// src/kagami/backend/snapshot.h — Backend.Snapshot (T-51).
//
// Spec trace: docs/spec/02-architecture.md §6.4;
// docs/impl/0003 T-51 (depends T-49).
//
// Snapshot management on top of backend::Store:
//   - createSnapshot / saveSnapshot write in one transaction; any failure
//     rolls back. Empty first/last snapshot ids get the new snapshot id.
//   - saveSnapshot stores a whole analysis (functions, defects with location,
//     events and notes, compilation units with diagnostics). The fingerprints
//     must already be assigned (backend::assignFingerprints).
//   - compareSnapshots is a multiset difference by fingerprint, in
//     fingerprint order; empty fingerprints are ignored. Snapshots written
//     with different fingerprint schemes are refused.

#pragma once

#include <string>
#include <vector>

#include "backend/store.h"

namespace kagami::backend {

struct SnapshotDiff {
  std::vector<DefectRecord> added; ///< target-only fingerprints, sorted
  std::vector<DefectRecord> fixed; ///< base-only fingerprints, sorted
  std::string error;
};

/// Create a snapshot and its defect rows atomically.
bool createSnapshot(Store& store, const SnapshotRecord& snapshot,
                    const std::vector<DefectRecord>& defects);

/// Store the result of one analysis as a snapshot, atomically.
bool saveSnapshot(Store& store, const SnapshotRecord& snapshot,
                  const std::vector<analysis::AnalysisResult>& results,
                  const std::vector<CompilationUnitRecord>& units = {});

/// Compare two snapshots by stable defect fingerprint.
SnapshotDiff compareSnapshots(Store& store, const std::string& baseSnapshot,
                              const std::string& targetSnapshot);

} // namespace kagami::backend
