// src/kagami/checkers/compare_before_assign.h — KGM-NUL-005 COMPARE_BEFORE_ASSIGN.
//
// An `if` or loop condition that compares a variable with null (`p`, `!p`,
// `p == 0`, `p != 0`) on a path that has not assigned it. The bare and `!`
// forms need a pointer.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class CompareBeforeAssignChecker final : public PathChecker {
 public:
  CompareBeforeAssignChecker();

  void onUninitRead(engine::Context& context, const engine::UninitEvent& event) override;
};

} // namespace kagami::checkers
