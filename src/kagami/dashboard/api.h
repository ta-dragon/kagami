// src/kagami/dashboard/api.h — REST API v0 (T-64).
//
// Spec trace: docs/spec/04-interfaces.md §6.2;
// docs/impl/0003 T-64 (depends T-49).
//
// v0 approach: deterministic endpoint cores, not a socket server (T-65).
//   - ApiOptions.path selects exactly /api/defects, /api/snapshots or
//     /api/rules; method must be GET. The response body is a compact JSON
//     array with fixed field order, and an empty list is exactly "[]".
//   - Store list order is ORDER BY id. Rules preserve CheckerRegistry
//     registration order, matching the T-61 rules CLI data layer.
//   - defects supports exact impact/state/checker filters and offset/limit
//     paging. pack/file/cwe/q filters, events and rich locations land later.
//   - T-66 adds PATCH /api/defects/{id}; it shares the T-61 triage transaction
//     with actor=api and returns the updated flat DefectRecord JSON object.
//   - snapshots lists Store::listSnapshots and rules lists CheckerRegistry
//     metadata plus its current enabled state. Persistent rule rows and
//     pack/deviation metadata remain later.
//   - exitCode is the core contract: 0 success, 2 Store/registry error,
//     3 usage/path error. httpStatus is for the later serve dispatcher:
//     200 success, 400 usage, 404 unknown path, 500 backend error.

#pragma once

#include "analysis/checker.h"
#include "backend/store.h"

#include <cstddef>
#include <string>

namespace kagami::dashboard {

struct ApiOptions {
  std::string method = "GET";
  std::string path;    ///< exact list path; query filters are fields below
  std::string impact;  ///< High|Medium|Low exact defect filter
  std::string state;   ///< new|confirmed|fp|fixed|deferred exact filter
  std::string checker; ///< exact checker id filter
  std::string pack;    ///< v0: pack filter lands later
  std::string file;    ///< v0: file filter lands later
  std::string cwe;     ///< v0: CWE filter lands later
  std::string q;       ///< v0: free-text query lands later
  std::string id;      ///< T-66 PATCH defect id or fingerprint selector
  std::string comment; ///< T-66 PATCH triage comment
  std::string expires; ///< T-66 PATCH expires label; evaluation lands later
  size_t offset = 0;   ///< defects paging; 0 = first row
  size_t limit = 0;    ///< 0 = unlimited, N = rows after offset
};

struct ApiResult {
  int exitCode = 0;     ///< 0 success, 2 backend error, 3 usage/path error
  int httpStatus = 200; ///< later serve: 200/400/404/500
  std::string output;   ///< deterministic compact JSON array (GET) or object (PATCH)
  std::string error;
};

ApiResult api(backend::Store& store, analysis::CheckerRegistry& registry,
              const ApiOptions& options);

} // namespace kagami::dashboard
