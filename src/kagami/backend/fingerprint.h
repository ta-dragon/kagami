// src/kagami/backend/fingerprint.h — Backend.Fingerprint (T-50).
//
// Spec trace: docs/spec/02-architecture.md §6.2 + ADR D4;
// docs/spec/01-requirements.md FR-DB-001; docs/impl/0003 T-50.
//
// Scheme v2 (docs/review/0001 R16). SHA-1 over length-prefixed fields:
//   scheme version, checker id, definition file ('/' separators), function
//   signature, sink anchor, then the causal events in execution order.
//   No line, column, seq or internal numbering (heapN/resN, CFG block labels)
//   participates; neither do notes, taxonomy, severity or triage state.
//   Only defects that are still identical get an occurrence index, assigned by
//   assignFingerprints over the whole (merged) analysis result.
//   Moving a file changes the value; snapshot matching has to carry it over.

#pragma once

#include <string>
#include <vector>

#include "analysis/defect.h"

namespace kagami::backend {

/// Version of the fingerprint definition; stored with every DB snapshot.
/// Fingerprints of different schemes are not comparable.
inline constexpr int kFingerprintScheme = 2;

/// Self-contained SHA-1 (useful for later content-hash tasks too).
std::string sha1Hex(const std::string& data);

/// Fingerprint of one defect on its own (occurrence index 0).
std::string fingerprintOf(const analysis::Defect& defect);

/// Assign the stable fingerprint to defect.fingerprint.
void computeFingerprint(analysis::Defect& defect);

/// The one post-analysis step that every output relies on: set each defect's
/// fingerprint (with occurrence indexes) and, when empty, its id. The result
/// does not depend on the order of `results`.
void assignFingerprints(std::vector<analysis::AnalysisResult>& results);

} // namespace kagami::backend
