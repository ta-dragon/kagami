// KAGAMI — Clang frontend (libclang C API).
//
// Lowers a translation unit into ir::TranslationUnit. The TU-IR is the
// isolation boundary: a future ASTConsumer-based backend can be swapped in
// behind this same interface (docs/impl/0001).

#pragma once

#include "core/tu_status.h"
#include "ir/ir.h"

#include <string>
#include <vector>

namespace kagami::frontend {

/// T-99: statements and expressions nested deeper than this are not read; the
/// function they are in counts as not analysed completely.
inline constexpr int kMaxNesting = 1000;

/// libclang parses on a thread of its own with 8 MB of stack unless told
/// otherwise, which it has to be before it is first used.
void prepareLibclang();

struct ParseOptions {
  std::vector<std::string> clangArgs; ///< Forwarded to clang (-I, -D, --std=, ...)
  bool keepGoing = true;              ///< Continue past errors (error recovery)
  /// T-81: keep system-header functions as declarations only (no body).
  bool skipSystemHeaderBodies = false;
  /// T-89: record linkage and field names (ir::TranslationUnit::symbols).
  bool linkage = false;
};

struct ParseResult {
  bool ok = false;
  std::string error;
  ir::TranslationUnit tu;
  /// T-75: how far the parse got, and the error/fatal diagnostics behind it.
  core::TuStatus status = core::TuStatus::Failed;
  std::vector<core::TuDiagnostic> errors;
  std::vector<std::string> files; ///< main file and every included file
  /// Coverage tokens (ns<<24 | kind) for the fuzz harness: ns 1=cursor kind,
  /// 2=CXType kind, 3=IR node kind. Sorted; empty when nothing collected.
  std::vector<uint32_t> coverage;
};

class ClangFrontend {
 public:
  ParseResult parse(const std::string& path, const ParseOptions& opts = {});

 private:
  ParseResult parseHere(const std::string& path, const ParseOptions& opts);
};

} // namespace kagami::frontend