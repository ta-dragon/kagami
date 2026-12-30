// src/kagami/backend/incremental.h — Backend.Incremental (T-53).
//
// Spec trace: docs/spec/02-architecture.md §7.3;
// docs/impl/0003 T-53 (depends T-43,T-49; SHA-1 helper from T-50).
//
// v0 approach: content-hash incremental TU selection:
//   - IncrementalOptions.dir/extensions are passed to T-43 scanDir;
//     snapshotId separates compilation_unit rows per snapshot.
//   - For each sorted TU path, read bytes and hash with T-50 sha1Hex.
//     A deterministic cu id is derived from snapshotId + normalized
//     source path. Existing rows are listed through Store and matching
//     content hashes go to unchanged; changed rows are upserted.
//   - IncrementalResult.changed/unchanged are sorted source paths;
//     non-TU scan entries and unreadable/missing directories are errors
//     or skipped as documented. No frontend reanalysis yet: changed is
//     the work list for the later parallel/analyze tasks.
//   - Store::insertCompilationUnit uses INSERT OR REPLACE and
//     listCompilationUnits(snapshotId) provides deterministic rows.
//   - T-89: a unit also counts as changed when the last analysis in the store
//     lists a changed one among the files it depends on (calls and globals
//     across units), and all do when a unit appears or disappears. A changed
//     unit that newly defines a name another one already called is not seen
//     here. `analyze` itself always re-analyses every unit, so no stored
//     result is stale.
//   - v0 limitations: no command/flag capture, no actual parse in this task;
//     headers are not hashed.

#pragma once

#include <string>
#include <vector>

#include "backend/store.h"
#include "capture/capture.h"

namespace kagami::backend {

struct IncrementalOptions {
  std::string dir;                     ///< T-43 scan root
  std::vector<std::string> extensions; ///< empty → T-43 default TU set
  std::string snapshotId = "incremental-v0";
};

struct IncrementalResult {
  std::vector<std::string> changed;   ///< sorted TU source paths
  std::vector<std::string> unchanged; ///< sorted skipped TU source paths
  std::string error;
};

/// Scan dir, hash TU contents, and return changed/unchanged work lists.
IncrementalResult incrementalScan(Store& store, const IncrementalOptions& options);

} // namespace kagami::backend
