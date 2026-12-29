// src/kagami/capture/build.h — Capture.Build (T-46).
//
// Spec trace: docs/spec/01-requirements.md FR-CAP-001;
// docs/spec/02-architecture.md §1.2; docs/impl/0003 T-46.
//
// runBuild starts the build with its own environment (the parent's is never
// modified) and a unique temporary call log per run. Compiler calls are seen
// through wrappers put first on PATH:
//   - wrapperProgram (kagami itself) linked as cl, clang-cl, clang, clang++,
//     gcc, g++, cc and c++ for every one of them found on PATH. A wrapper
//     records its arguments (response files expanded) and runs the real one;
//   - or scripts in wrapperDir that append "<directory>\t<command>" lines to
//     %KAGAMI_BUILD_LOG%.
// Builds that call a compiler by full path (CMake caches, MSBuild) are not
// seen; capture their compile_commands.json instead.

#pragma once

#include <optional>
#include <string>
#include <vector>

namespace kagami::capture {

struct BuildCall {
  std::string directory;              ///< compiler current directory
  std::string command;                ///< full compiler command and arguments
  std::string file;                   ///< recognized TU source, empty for non-TU calls
  std::string output;                 ///< -o output object, empty when unknown
  std::vector<std::string> arguments; ///< compiler first; empty for script records
};

struct BuildOptions {
  std::string buildCommand;           ///< shell command line, used when arguments is empty
  std::vector<std::string> arguments; ///< command after `kagami build --`
  std::string wrapperProgram;         ///< program to link as compiler wrappers
  std::string wrapperDir;             ///< directory containing compiler wrappers
  std::string logPath;                ///< call log; empty → unique temporary file
  std::string compileDbPath;          ///< optional compile_commands.json output
};

struct BuildResult {
  std::vector<BuildCall> calls; ///< sorted by directory/command
  std::string compileDbJson;    ///< generated compile_commands.json text
  std::string error;            ///< non-empty on build/log/output failure
  int exitCode = -1;            ///< exit code of the build
};

/// Execute a build with wrapper recording and return captured calls.
BuildResult runBuild(const BuildOptions& opts);

/// Exit code of the real compiler when this process was started as a compiler
/// wrapper of runBuild; nothing otherwise.
std::optional<int> runCompilerWrapper(const std::vector<std::string>& args);

/// Emit deterministic compile_commands.json for recognized TU calls.
std::string compileDbJson(const std::vector<BuildCall>& calls);

} // namespace kagami::capture
