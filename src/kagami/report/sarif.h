// src/kagami/report/sarif.h — Report.Sarif (T-57).
//
// Spec trace: docs/spec/04-interfaces.md §5;
// docs/impl/0003 T-57 (depends T-56; consumes Report.results).
//
// v0 approach: compact deterministic SARIF 2.1.0 export:
//   - SarifOptions.snapshotId becomes runs[].automationDetails.id; empty
//     omits automationDetails. toolName/toolVersion default to KAGAMI/0.1.0.
//   - tool.driver.rules is deduplicated by checker id. For duplicate ids the
//     lexicographically smallest complete rule JSON wins; std::map iteration
//     gives deterministic rule order. Results are not deduplicated and are
//     sorted by their complete JSON representation.
//   - Rule properties contain cwe/integrity/impact/standards/pack/kind and
//     fixable=false. Result mapping is High→error, Medium→warning,
//     Low→note; message/locations/relatedLocations/codeFlows/
//     partialFingerprints.kagami/v2/suppressions/properties.state/fixes are
//     emitted in that fixed order. Empty v0 arrays are explicit.
//   - Events are sorted by (seq,kind,symbol,value,condition,taken,location)
//     before relatedLocations/codeFlows emission; invalid file/line locations
//     are omitted and nonpositive columns default to 1. Notes used in the
//     message are sorted before joining. No fix model yet: fixes is [].
//   - Empty fingerprints use T-50 fingerprintOf; nonempty fingerprints are
//     emitted verbatim. This is compact JSON without a schema-validation
//     library; SARIF schema validation lands with the CLI/report tasks.

#pragma once

#include "report/json.h"

#include <cstddef>
#include <string>

namespace kagami::report {

struct SarifOptions {
  std::string snapshotId; ///< runs[].automationDetails.id; empty omits it
  std::string toolName = "KAGAMI";
  std::string toolVersion = "0.1.0";
};

struct SarifResult {
  std::string json;   ///< compact SARIF, empty on error
  size_t rules = 0;   ///< unique checker-rule count
  size_t results = 0; ///< emitted defect result count (duplicates preserved)
  std::string error;
};

SarifResult sarifToJson(const Report& report, const SarifOptions& options = {});

/// Write compact SARIF to path, creating parent directories as needed.
bool saveSarif(const std::string& path, const Report& report, const SarifOptions& options,
               std::string& error);

} // namespace kagami::report
