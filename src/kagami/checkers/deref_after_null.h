// src/kagami/checkers/deref_after_null.h — KGM-NUL-003 DEREF_AFTER_NULL.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// A dereference of a null that replaced a valid pointer on the same path.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class DerefAfterNullChecker final : public PathChecker {
 public:
  DerefAfterNullChecker();
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
};

} // namespace kagami::checkers
