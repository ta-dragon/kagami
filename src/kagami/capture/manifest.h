// src/kagami/capture/manifest.h — Capture.Manifest (T-47).
//
// Spec trace: docs/spec/02-architecture.md §1.3;
// docs/impl/0003 T-47 (round-trip + order determinism; depends T-43).
//
// v0 approach: a hand-rolled JSON subset for the spec manifest shape:
//   - Manifest retains version, toolchain {id, version, target}, and
//     compilationUnits (id/source/language/std/command/defines/includes/
//     output/isGenerated).
//   - manifestToJson canonicalizes units by (source, id, command) and
//     sorts defines/includes before emission; loadManifest canonicalizes
//     the loaded model too, so reversing input order is immaterial.
//   - manifestFromScan converts T-43 ScanEntry TU paths into sorted units
//     with deterministic tu-0001, tu-0002, ... IDs; skipped entries are
//     omitted (the full spec has no skipped array).
//   - saveManifest writes the canonical JSON; loadManifest reports errors
//     in Manifest.error. Empty manifests are valid and round-trip.
//
// v0 limitations: no anchors/aliases, no nested object-valued unit fields,
// strings may not contain unescaped braces/brackets, and unknown keys are
// ignored. JSON string escapes (quote, backslash, control chars) are
// supported so ordinary paths/commands round-trip.

#pragma once

#include <string>
#include <vector>

#include "capture/capture.h"

namespace kagami::capture {

struct ToolchainInfo {
  std::string id;
  std::string version;
  std::string target;
};

struct ManifestUnit {
  std::string id;
  std::string source;
  std::string language;
  std::string standard; ///< spec key "std"
  std::string command;
  std::vector<std::string> defines;
  std::vector<std::string> includes;
  std::string output;
  bool isGenerated = false;
};

struct Manifest {
  int version = 1;
  ToolchainInfo toolchain;
  std::vector<ManifestUnit> compilationUnits;
  std::string error; ///< non-empty on load/save failure
};

/// Convert T-43 scan entries to a canonical manifest (TU entries only).
Manifest manifestFromScan(const std::vector<ScanEntry>& entries, ToolchainInfo toolchain = {});

/// Emit canonical spec-shaped JSON. The input manifest is not mutated.
std::string manifestToJson(const Manifest& manifest);

/// Load a manifest JSON subset; errors are returned in Manifest.error.
Manifest loadManifest(const std::string& path);

/// Write canonical JSON; false + error when the file cannot be written.
bool saveManifest(const Manifest& manifest, const std::string& path, std::string& error);

} // namespace kagami::capture
