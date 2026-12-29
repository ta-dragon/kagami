// src/kagami/checkers/use_after_free.h — KGM-MEM-003 USE_AFTER_FREE.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// A dereference, here or inside a library function that reads its argument,
// of an object the path already released. Releasing it again is DOUBLE_FREE.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class UseAfterFreeChecker final : public PathChecker {
 public:
  UseAfterFreeChecker();
  void onDeref(engine::Context& context, const engine::DerefEvent& event) override;
  void onHandleUse(engine::Context& context, const engine::DerefEvent& event) override;
  void onReturn(engine::Context& context, const engine::ReturnEvent& event) override;
};

} // namespace kagami::checkers
