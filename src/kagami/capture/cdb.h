// src/kagami/capture/cdb.h — Capture.CDB (T-45).
//
// Spec trace: docs/spec/02-architecture (compile db); docs/impl/0003
// T-45.
//
// v0 approach: hand-rolled JSON subset parser for
// compile_commands.json:
//   - Per-object scan (between '{' and '}'): extract "file",
//     "command" (string) or "arguments" (array of strings, joined
//     with spaces). "directory" keys ignored.
//   - CompileDB.tuToCommand: file path → flags/command string.
//   - lookupCommand(db, file): exact match; "" when absent.
//   - Empty entries → load error ("no TU entries").
//
// v0 limitations: no escape sequences beyond \" and \\; object
// order independent (file/command/arguments in any order within
// the same {} block). Determinism pinned in tests.

#pragma once

#include <map>
#include <string>

namespace kagami::capture {

struct CompileDB {
  std::map<std::string, std::string> tuToCommand; ///< file → flags
  std::string error;
};

/// Load a compile_commands.json file (JSON subset).
CompileDB loadCompileDB(const std::string& path);

/// Exact file lookup; "" when absent.
std::string lookupCommand(const CompileDB& db, const std::string& file);

} // namespace kagami::capture