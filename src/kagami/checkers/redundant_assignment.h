// src/kagami/checkers/redundant_assignment.h — KGM-STY-007 (CWE-563): a value
// assigned to a local variable and never read, proven by liveness on the CFG.

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class RedundantAssignmentChecker : public flow::FlowChecker {
 public:
  RedundantAssignmentChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
