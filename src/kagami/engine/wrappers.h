// src/kagami/engine/wrappers.h — what a project's own functions are, read off
// their bodies (T-95).
//
// Allocation and release wrappers need nothing here: their calls are followed
// (engine/call.cpp). This is what following alone gets wrong or misses.

#pragma once

#include "ir/ir.h"
#include "midend/cfg.h"

#include <cstddef>
#include <map>
#include <optional>
#include <set>

namespace kagami::engine {

/// Facts about the functions of one unit, each computed once.
class WrapperFacts {
 public:
  explicit WrapperFacts(const ir::TranslationUnit* tu) : tu_(tu) {}

  /// `xmalloc`, `assume`, `foo_free`: short enough to be followed at any depth
  /// a wrapper of a wrapper reaches.
  static bool small(const ir::Node& fn, const midend::Cfg& cfg);

  /// `unref`: frees only when a counter it decrements says so. Following it
  /// would take two calls in a row for a double free.
  bool releasesReference(const ir::Node& fn);

  /// `if (!list) return NULL;`: when `ret`, a `return` of a null constant, is
  /// guarded only by checks that the arguments are valid (not null, in range),
  /// the indices of the parameters they read. Its
  /// null answers a question the caller asked, so an untested result is no
  /// defect of its own; nullptr also when most callers do test the result.
  const std::set<size_t>* precondition(const ir::Node& fn, const ir::Node* ret);

 private:
  bool mostCallersTest(int declId);
  void countCallers();

  const ir::TranslationUnit* tu_;
  std::map<const ir::Node*, bool> reference_;
  std::map<const ir::Node*, std::map<const ir::Node*, std::set<size_t>>> guards_;
  struct Callers {
    size_t calls = 0, tested = 0;
  };
  std::optional<std::map<int, Callers>> callers_; ///< by callee declId
};

} // namespace kagami::engine
