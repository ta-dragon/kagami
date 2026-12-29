// src/kagami/cli/capture_command.h — `kagami capture` and `kagami build` (T-82).
//
// Spec trace: docs/spec/04-interfaces.md §1.1/§1.2.

#pragma once

namespace kagami::cli {

/// argv as main receives it (argv[1] is the command).
int cmdCapture(int argc, char** argv);
int cmdBuild(int argc, char** argv);

} // namespace kagami::cli
