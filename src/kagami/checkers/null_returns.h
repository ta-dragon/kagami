// src/kagami/checkers/null_returns.h — KGM-NUL-002 NULL_RETURNS.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/review/0001 R09.
//
// A dereference of a value that a call returned and may be null (a library
// function model, or a function of this TU whose own returns may be null), on
// a path that has not checked it. Paths that found it null are FORWARD_NULL's.
// Unknown functions are not evidence. Integrity 2: the callee *may* return null.

#pragma once

#include "checkers/path_checker.h"

#include <set>
#include <string>

namespace kagami::checkers {

class NullReturnsChecker final : public PathChecker {
 public:
  NullReturnsChecker();
  void onUncheckedStore(engine::Context&, const engine::UncheckedStoreEvent&) override;
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;

  /// Treat calls of `name` as possibly returning null (single-function runs,
  /// which have no summary of the TU).
  void addNullReturnFunction(std::string name) { nullFns_.insert(std::move(name)); }

 private:
  std::set<std::string> nullFns_;
};

} // namespace kagami::checkers
