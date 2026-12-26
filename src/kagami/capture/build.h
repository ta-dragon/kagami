// src/kagami/capture/build.h — Capture.Build (T-46).
//
// Spec trace: docs/spec/01-requirements.md FR-CAP-001;
// docs/spec/02-architecture.md §1.2; docs/impl/0003 T-46.
//
// v0 approach: a build wrapper records compiler invocations and emits a
// compile_commands.json subset:
//   - BuildOptions.buildCommand is executed with std::system. wrapperDir
//     is prepended to PATH so fake compiler wrappers (cl/gcc/clang) can
//     record calls. The wrapper log format is one line per invocation:
//         <current-directory>\t<full compiler command>
//   - runBuild reads the log, retains directory/command, extracts a TU
//     source and -o output when recognizable, sorts calls, and writes
//     compileDbJson (and optionally compileDbPath).
//   - compileDbJson emits standard directory/file/command objects only;
//     BuildCall.output is retained for the later T-47 manifest.
//   - Calls without a recognized .c/.cpp/.cc/.cxx source are retained in
//     calls but are not emitted into the compile db.
//
// v0 limitations: Windows-first wrapper scripts; whitespace tokenization
// (quoted whitespace in a source path is not supported); lowercase TU
// extensions only; one source per compiler invocation. Determinism is
// pinned by sorting before JSON emission.

#pragma once

#include <string>
#include <vector>

namespace kagami::capture {

struct BuildCall {
  std::string directory; ///< compiler current directory
  std::string command;   ///< full compiler command and arguments
  std::string file;      ///< recognized TU source, empty for non-TU calls
  std::string output;    ///< -o output object, empty when unknown
};

struct BuildOptions {
  std::string buildCommand;  ///< command after `kagami build --`
  std::string wrapperDir;    ///< directory containing compiler wrappers
  std::string logPath;       ///< call log; empty → system temp default
  std::string compileDbPath; ///< optional compile_commands.json output
};

struct BuildResult {
  std::vector<BuildCall> calls; ///< sorted by directory/command
  std::string compileDbJson;    ///< generated compile_commands.json text
  std::string error;            ///< non-empty on build/log/output failure
  int exitCode = -1;            ///< std::system result
};

/// Execute a build with wrapper recording and return captured calls.
BuildResult runBuild(const BuildOptions& opts);

/// Emit deterministic compile_commands.json for recognized TU calls.
std::string compileDbJson(const std::vector<BuildCall>& calls);

} // namespace kagami::capture
