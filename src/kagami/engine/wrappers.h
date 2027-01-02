// src/kagami/engine/wrappers.h — what a project's own functions are, read off
// their bodies (T-95).
//
// Allocation and release wrappers need nothing here: their calls are followed
// (engine/call.cpp). This is what following alone gets wrong or misses.

#pragma once

#include "engine/models.h"
#include "ir/ir.h"
#include "midend/cfg.h"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>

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

  /// Functions without a body here whose pointer result the unit mostly tests
  /// for null (of three calls or more): by its own evidence they may return
  /// null, and the calls that do not test are the exception.
  std::set<int> nullableByUse();

  /// external_models.h allocatorByDeclaration for a function declared as
  /// `type`, looked up once.
  const FunctionModel* allocator(const std::string& name, const ir::Type* type, int declId);

  /// `p->close` is a function pointer that other code of the unit tests before
  /// it calls it, and `fn` does not: there it may well be null.
  bool optionalCallback(const ir::Node& fn, int field);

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

  /// What the whole unit does with results and members, each test counted for
  /// the assignment before it.
  struct Uses {
    std::map<int, Callers> results;                        ///< by callee declId
    std::set<int> pointers;                                ///< callees with a pointer result
    std::set<int> defined;                                 ///< functions with a body
    std::map<int, std::set<const ir::Node*>> tests, calls; ///< by field: functions
  };
  const Uses& uses();
  std::optional<Uses> uses_;
  std::map<int, const FunctionModel*> allocators_; ///< by callee declId
};

} // namespace kagami::engine
