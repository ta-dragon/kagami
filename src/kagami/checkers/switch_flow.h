// src/kagami/checkers/switch_flow.h — switch statements: KGM-LOG-007
// MISSING_BREAK (CWE-484) and KGM-LOG-008 MISSING_DEFAULT (CWE-478).

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class MissingBreakChecker : public flow::FlowChecker {
 public:
  MissingBreakChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

class MissingDefaultChecker : public flow::FlowChecker {
 public:
  MissingDefaultChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
