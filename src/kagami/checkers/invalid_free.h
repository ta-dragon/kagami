// src/kagami/checkers/invalid_free.h — KGM-MEM-005 INVALID_FREE.
//
// Spec trace: docs/spec/03-checkers.md; docs/impl/0003 T-92.
//
// Release of an address no allocator returned: a variable, array, string literal
// or alloca block (CWE 590), or a place inside a heap block (CWE 761).

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class InvalidFreeChecker final : public PathChecker {
 public:
  InvalidFreeChecker();
  void onInvalidRelease(engine::Context& context,
                        const engine::InvalidReleaseEvent& event) override;
};

} // namespace kagami::checkers
