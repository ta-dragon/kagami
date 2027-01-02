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

/// The member whose element is accessed: `s->buf[i]`, `*(s->buf + i)`,
/// `*s->next++`; -1 when it is none.
int memberOfElement(const ir::Node* access);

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

  /// `p->close` is a function pointer that most code of the unit calling it
  /// tests first, and `fn` does not: there it may well be null.
  bool optionalCallback(const ir::Node& fn, int field);

  /// The unit writes single elements of the buffer in this member
  /// (`s->queue[i] = c`).
  bool fillsBuffer(int field);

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
    std::map<int, std::set<const ir::Node*>> callers;      ///< by callee declId: functions
    std::set<int> filled;                                  ///< fields: `x->f[i] = ..`
  };
  const Uses& uses();
  std::optional<Uses> uses_;
};

} // namespace kagami::engine
