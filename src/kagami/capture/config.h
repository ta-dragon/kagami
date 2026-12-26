// src/kagami/capture/config.h — Capture.Config (T-44).
//
// Spec trace: docs/spec/04 (config §2); docs/spec/02 §7.5/§7.7;
// docs/impl/0003 T-44.
//
// v0 approach: hand-rolled YAML subset parser + hierarchy merge:
//   - Subset grammar (documented):
//       checkLevel: <1|2|3>
//       checkers:
//         - KGM-XXX-NNN: on|off
//       suppressions:
//         - file: <path>
//           line: <int>
//           checker: <KGM-ID>
//     Unknown keys ignored; blank lines and '#' comments skipped.
//   - checkLevel outside 1..3 → load error (checkLevel stays 0 =
//     unset).
//   - mergeConfigs(base, override): override wins per-key
//     (checkLevel, checker on/off); suppressions concatenate
//     (base + override).
//
// v0 limitations: no anchors/aliases; single-file configs only
// (hierarchy = base + one override). Determinism pinned in tests.

#pragma once

#include <map>
#include <string>
#include <vector>

namespace kagami::capture {

struct Suppression {
  std::string file;
  int line = 0;
  std::string checker;
};

struct Config {
  int checkLevel = 0;                         ///< 0 = unset; 1..3 valid
  std::map<std::string, bool> checkerEnabled; ///< id → enabled
  std::vector<Suppression> suppressions;
  std::string error; ///< non-empty on load/parse failure
};

/// Load a config file (YAML subset).
Config loadConfig(const std::string& path);

/// Hierarchy merge: override wins per-key.
Config mergeConfigs(const Config& base, const Config& over);

} // namespace kagami::capture