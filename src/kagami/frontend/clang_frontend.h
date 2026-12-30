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
};

} // namespace kagami::frontend