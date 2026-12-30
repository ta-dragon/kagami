// src/kagami/checkers/reachable_assert.h — KGM-LOG-015 REACHABLE_ASSERT
// (CWE-617): an assert that fails on the values the function gives it, or that
// outside input can make fail.

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class ReachableAssertChecker : public flow::FlowChecker {
 public:
  ReachableAssertChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
