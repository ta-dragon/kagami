// src/kagami/core/tu_status.h — did a translation unit parse? (T-75, R05)

#pragma once

#include <string>
#include <vector>

namespace kagami::core {

/// complete: no error diagnostics. partial: error diagnostics, results cover
/// only what clang recovered. failed: fatal error, no AST, or unreadable.
enum class TuStatus { Complete, Partial, Failed };

inline const char* tuStatusName(TuStatus status) {
  switch (status) {
  case TuStatus::Complete:
    return "complete";
  case TuStatus::Partial:
    return "partial";
  case TuStatus::Failed:
    return "failed";
  }
  return "failed";
}

/// One error/fatal diagnostic.
struct TuDiagnostic {
  std::string severity; ///< "error" | "fatal"
  std::string file;     ///< empty when the diagnostic has no location
  int line = 0;
  int column = 0;
  std::string message;
};

struct TuRecord {
  std::string file;
  TuStatus status = TuStatus::Complete;
  std::vector<TuDiagnostic> diagnostics;
  std::string configuration; ///< T-82: set when a file has several units
};

/// "file:line:col: severity: message" (location omitted when unknown).
inline std::string formatDiagnostic(const TuDiagnostic& d) {
  std::string out;
  if (!d.file.empty())
    out += d.file + ":" + std::to_string(d.line) + ":" + std::to_string(d.column) + ": ";
  return out + d.severity + ": " + d.message;
}

} // namespace kagami::core
