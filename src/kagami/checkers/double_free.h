// src/kagami/checkers/double_free.h — KGM-MEM-004 DOUBLE_FREE.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// A release of an object the path already released (free, delete, realloc),
// through any alias.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class DoubleFreeChecker final : public PathChecker {
 public:
  DoubleFreeChecker();
  void onRelease(engine::Context& context, const engine::ReleaseEvent& event) override;
};

} // namespace kagami::checkers
