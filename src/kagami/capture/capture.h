// src/kagami/capture/capture.h — Capture.Scan (T-43).
//
// Spec trace: docs/spec/02-architecture.md (capture); docs/impl/0003
// T-43 (scan mode: TU enumeration + include/filter + manifest).
//
// v0 approach: recursive directory walk with extension filtering:
//   - scanDir(opts): walk opts.dir recursively; regular files whose
//     extension is in opts.extensions (empty → default
//     {.c, .cpp, .cc, .cxx}) are TUs; everything else is skipped.
//   - Entries are sorted by path (deterministic); paths use
//     generic_string (forward slashes).
//   - manifestJson(entries): hand-rolled JSON with "tus" / "skipped"
//     arrays (the round-trip manifest lands with T-47).
//
// v0 limitations: lowercase extensions only; symlinks followed;
// unreadable dirs skipped silently. Determinism pinned in tests.

#pragma once

#include <string>
#include <vector>

namespace kagami::capture {

struct ScanOptions {
  std::string dir;                     ///< directory to scan
  std::vector<std::string> extensions; ///< empty → default TU set
};

struct ScanEntry {
  std::string path; ///< generic (forward-slash) path
  bool tu = false;  ///< true when the extension matches
};

struct ScanResult {
  std::vector<ScanEntry> entries; ///< sorted by path
  std::string manifestJson;       ///< v0 manifest content
};

/// Walk dir and collect entries; empty extensions → default set.
ScanResult scanDir(const ScanOptions& opts);

/// Hand-rolled manifest JSON (tus/skipped arrays, sorted).
std::string manifestJson(const std::vector<ScanEntry>& entries);

} // namespace kagami::capture