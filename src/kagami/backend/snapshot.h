// src/kagami/backend/snapshot.h — Backend.Snapshot (T-51).
//
// Spec trace: docs/spec/02-architecture.md §6.4;
// docs/impl/0003 T-51 (depends T-49).
//
// v0 approach: snapshot management on top of backend::Store:
//   - createSnapshot(store, snapshot, defects): BEGIN IMMEDIATE,
//     insertSnapshot + insertDefect in one transaction, COMMIT; any
//     failure ROLLBACKs. Empty defect snapshot/first/last ids are filled
//     with the new snapshot id. Defect rows always belong to this snapshot.
//   - compareSnapshots(store, base, target): verify both snapshot ids,
//     list defects by snapshot, group by fingerprint (first row by defect
//     id wins for duplicates), and return added = target-base and fixed =
//     base-target. std::map iteration gives deterministic fingerprint
//     order. Comparing a snapshot with itself yields empty sets.
//   - v0 limitations: one record per fingerprint for comparison; empty
//     fingerprints are ignored; no snapshot GC/export yet.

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

/// Compare two snapshots by stable defect fingerprint.
SnapshotDiff compareSnapshots(Store& store, const std::string& baseSnapshot,
                              const std::string& targetSnapshot);

} // namespace kagami::backend
