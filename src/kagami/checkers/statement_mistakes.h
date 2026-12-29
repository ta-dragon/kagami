// src/kagami/checkers/statement_mistakes.h — mistakes visible in one statement:
// KGM-LOG-012 MISLEADING_BLOCK (CWE-483), KGM-LOG-013 OPERATOR_MISUSE
// (CWE-480/481/482) and KGM-LOG-004 TAUTOLOGICAL_EXPR (CWE-570/571).

#pragma once

#include "checkers/flow_util.h"

namespace kagami::checkers {

class MisleadingBlockChecker : public flow::FlowChecker {
 public:
  MisleadingBlockChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

class OperatorMisuseChecker : public flow::FlowChecker {
 public:
  OperatorMisuseChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

class TautologicalExprChecker : public flow::FlowChecker {
 public:
  TautologicalExprChecker();

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override;
};

} // namespace kagami::checkers
