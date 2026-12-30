// src/kagami/checkers/endless.h — KGM-LOG-010 INFINITE_LOOP (CWE-835) and
// KGM-LOG-014 UNBOUNDED_RECURSION (CWE-674).

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class InfiniteLoopChecker : public flow::FlowChecker {
 public:
  InfiniteLoopChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

class UnboundedRecursionChecker : public flow::FlowChecker {
 public:
  UnboundedRecursionChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
