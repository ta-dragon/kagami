// src/kagami/backend/determinism.h — Backend.Determinism (T-54).
//
// Spec trace: docs/spec/02-architecture.md §7.4;
// docs/impl/0003 T-54 (depends T-51; SHA-1 helper from T-50).
//
// v0 approach: canonical snapshot hash:
//   - canonicalSnapshotHash(snapshot, defects) serializes semantic snapshot
//     metadata (project/captureHash/toolchain/statsJson) with length-prefixed
//     fields. Run-local snapshot.id/createdAt are excluded.
//   - Defect rows are canonicalized by fingerprint, checker id, integrity,
//     impact and state. Row id, snapshot ids, first/last snapshot ids and the
//     occurrence count are excluded as DB identity and history. Empty fingerprints
//     are ignored (the same v0 convention as T-51 snapshot compare).
//   - Canonical defect records are sorted lexicographically without
//     deduplication; duplicate records remain significant. The sorted
//     canonical stream is hashed with T-50 sha1Hex.
//   - snapshotHash(store, snapshotId) verifies the snapshot through T-49
//     listSnapshots, lists its defects through ORDER BY id, then hashes the
//     canonical semantic rows. Missing snapshots and closed stores return
//     an error and an empty hash.
//   - v0 limitations: compilation_unit/function/event/location rows are not hashed;
//     metadata that is run-local beyond id/createdAt is caller's responsibility.

#pragma once

#include <string>
#include <vector>

#include "backend/store.h"

namespace kagami::backend {

struct SnapshotHashResult {
  std::string hash; ///< lowercase SHA-1, empty on error
  std::string error;
};

/// Hash semantic snapshot + defect rows, independent of DB/run-local ids.
std::string canonicalSnapshotHash(const SnapshotRecord& snapshot,
                                  const std::vector<DefectRecord>& defects);

/// Load one snapshot and hash its deterministic semantic contents.
SnapshotHashResult snapshotHash(Store& store, const std::string& snapshotId);

} // namespace kagami::backend
