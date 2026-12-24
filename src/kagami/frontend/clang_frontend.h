// KAGAMI — Clang frontend (libclang C API).
//
// Lowers a translation unit into ir::TranslationUnit. The TU-IR is the
// isolation boundary: a future ASTConsumer-based backend can be swapped in
// behind this same interface (docs/impl/0001).

#pragma once

#include "ir/ir.h"

#include <string>
#include <vector>

namespace kagami::frontend {

struct ParseOptions {
  std::vector<std::string> clangArgs; ///< Forwarded to clang (-I, -D, --std=, ...)
  bool keepGoing = true;              ///< Continue past errors (error recovery)
};

struct ParseResult {
  bool ok = false;
  std::string error;
  ir::TranslationUnit tu;
};

class ClangFrontend {
 public:
  ParseResult parse(const std::string& path, const ParseOptions& opts = {});
};

} // namespace kagami::frontend