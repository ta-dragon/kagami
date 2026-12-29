// src/kagami/checkers/off_by_one.h — KGM-BUF-003 OFF_BY_ONE.
//
// Two shapes, neither of which KGM-BUF-001 reports at the same place:
//   - a loop condition whose bound is one more (or `X - 1` with `<`, one
//     less) than the length of the array its body indexes with the loop
//     variable;
//   - an access whose index may equal the symbolic size of the block
//     (`for (i = 0; i <= n; i++) p[i]` with p = malloc(n)).

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class OffByOneChecker final : public PathChecker {
 public:
  OffByOneChecker();

  void onOperator(engine::Context& context, const engine::OperatorEvent& event) override;
  void onIndex(engine::Context& context, const engine::IndexEvent& event) override;
};

} // namespace kagami::checkers
