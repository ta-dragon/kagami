// src/kagami/checkers/lock_usage.h — KGM-CONC-005 LOCK_MISUSE: a mutex locked
// twice (CWE-764), unlocked twice (CWE-765), unlocked without being locked
// (CWE-832) or still held on an early return (CWE-667).

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class LockUsageChecker : public flow::FlowChecker {
 public:
  LockUsageChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
