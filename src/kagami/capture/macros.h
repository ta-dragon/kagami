// src/kagami/capture/macros.h — Capture.Macros (T-48).
//
// Spec trace: docs/spec/02-architecture.md §2.3;
// docs/impl/0003 T-48 (depends T-45).
//
// v0 approach: capture-time macro/branch model:
//   - captureMacros reads #define lines and records object-like and
//     function-like macro candidates (name, raw definition, functionLike,
//     file/line). Active -D arguments are retained as sorted define
//     strings. Records are sorted by (file, line, name).
//   - diffMacroBranches parses the same TU twice with base/variant
//     clangArgs through ClangFrontend, collects sorted function-name
//     sets, computes added/removed names, and compares ir::dumpJson
//     output. astChanged is true exactly when the two IR JSON texts
//     differ; identical arguments produce an empty name diff.
//   - v0 limitations: line-based #define recognition (no comments/
//     continuations), no function-like expansion candidates beyond the
//     raw definition, and __FILE__/__LINE__ normalization lands later.

#pragma once

#include <string>
#include <vector>

namespace kagami::capture {

struct MacroDefinition {
  std::string name;
  std::string definition; ///< raw text following the macro name
  bool functionLike = false;
  std::string file;
  unsigned line = 0;
};

struct MacroCapture {
  std::vector<MacroDefinition> macros;
  std::vector<std::string> defines; ///< active -D arguments, sorted
  std::string error;
};

struct MacroDiff {
  bool ok = false;
  std::string error;
  std::vector<std::string> baseFunctions; ///< sorted unique names
  std::vector<std::string> variantFunctions;
  std::vector<std::string> added;   ///< variant - base
  std::vector<std::string> removed; ///< base - variant
  std::string baseJson;
  std::string variantJson;
  bool astChanged = false;
};

/// Capture #define candidates and active -D arguments from a source file.
MacroCapture captureMacros(const std::string& path, std::vector<std::string> clangArgs = {});

/// Parse base/variant configurations and diff their lowered function sets.
MacroDiff diffMacroBranches(const std::string& path, const std::vector<std::string>& baseArgs,
                            const std::vector<std::string>& variantArgs);

} // namespace kagami::capture
