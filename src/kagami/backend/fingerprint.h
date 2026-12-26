// src/kagami/backend/fingerprint.h — Backend.Fingerprint (T-50).
//
// Spec trace: docs/spec/02-architecture.md §6.2 + ADR D4;
// docs/spec/01-requirements.md FR-DB-001; docs/impl/0003 T-50.
//
// v0 approach: stable SHA-1 identity, independent of run-local identity
// and absolute source positions:
//   - sha1Hex(data): self-contained SHA-1, lowercase 40 hex digits.
//   - fingerprintOf(defect): canonical input = checker id + function /
//     symbol path + normalized events. Each event is represented by
//     (kind, symbol, value, condition, hasTaken, taken), sorted
//     lexicographically; seq and every SourceLocation field are omitted.
//     Length-prefixed fields make the canonical stream unambiguous.
//   - computeFingerprint(defect): assigns defect.fingerprint.
//   - Primary defect location, notes, taxonomy, integrity, impact, state,
//     run id and snapshot fields do not participate (ADR D4: line shifts
//     keep the same identity). Event content / symbol / checker changes
//     do change it.
//   - v0 limitations: symbol paths are compared textually (no C++ ABI
//     mangling yet); duplicate normalized events are preserved, not
//     deduplicated, so occurrence multiplicity remains significant.

#pragma once

#include <string>

#include "analysis/defect.h"

namespace kagami::backend {

/// Self-contained SHA-1 (useful for later content-hash tasks too).
std::string sha1Hex(const std::string& data);

/// Stable fingerprint for the T-01 defect subset.
std::string fingerprintOf(const analysis::Defect& defect);

/// Assign the stable fingerprint to defect.fingerprint.
void computeFingerprint(analysis::Defect& defect);

} // namespace kagami::backend
