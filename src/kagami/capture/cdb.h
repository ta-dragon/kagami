// src/kagami/capture/cdb.h — Capture.CDB (T-45, T-82).
//
// Spec trace: docs/spec/04-interfaces.md §1.2.
//
// compile_commands.json is read with the JSON reader. Each entry keeps its
// arguments as an array: "arguments" as is, else "command" split by
// quotingFor(). Response files are not expanded here. A file may have several
// entries (configurations).

#pragma once

#include <map>
#include <string>
#include <vector>

#include "capture/command.h"

namespace kagami::capture {

struct CompileEntry {
  std::string directory;              ///< absolute; "directory", else the database's
  std::string file;                   ///< as written
  std::string output;                 ///< "output", may be empty
  std::vector<std::string> arguments; ///< compiler first
  Quoting quoting = Quoting::Posix;
};

struct CompileDB {
  std::vector<CompileEntry> entries; ///< file order
  /// file → command text ("arguments" joined with spaces); the last entry wins.
  std::map<std::string, std::string> tuToCommand;
  std::string error;
};

/// Load a compile_commands.json file.
CompileDB loadCompileDB(const std::string& path);

/// Exact file lookup; "" when absent.
std::string lookupCommand(const CompileDB& db, const std::string& file);

} // namespace kagami::capture
