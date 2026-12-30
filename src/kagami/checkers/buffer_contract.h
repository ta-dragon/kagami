// src/kagami/checkers/buffer_contract.h — the buffer checkers about what a
// call was told or what its buffer holds (T-90): KGM-BUF-004, -005, -006 and
// KGM-MEM-007. The findings come from checkers/buffer_access.h.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

/// A size argument that does not fit its use: `strncat(d, s, sizeof d)`, or
/// `sizeof(pointer)` given for what the pointer points to.
class BufferSizeMismatchChecker : public PathChecker {
 public:
  BufferSizeMismatchChecker();
  void onCall(engine::Context& context, const engine::CallEvent& event) override;
};

/// A string function reading an object without a terminating NUL.
class MissingNulTerminationChecker : public PathChecker {
 public:
  MissingNulTerminationChecker();
  void onCall(engine::Context& context, const engine::CallEvent& event) override;
};

/// `gets`, `%s` without a width: nothing bounds what is stored.
class StrFuncMisuseChecker : public PathChecker {
 public:
  StrFuncMisuseChecker();
  void onCall(engine::Context& context, const engine::CallEvent& event) override;
};

/// An allocation too small for its use: smaller than the type, or without
/// room for the terminator.
class AllocSizeMismatchChecker : public PathChecker {
 public:
  AllocSizeMismatchChecker();
  void onIndex(engine::Context& context, const engine::IndexEvent& event) override;
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
  void onCall(engine::Context& context, const engine::CallEvent& event) override;
};

} // namespace kagami::checkers
