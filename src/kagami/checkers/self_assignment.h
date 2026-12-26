// src/kagami/checkers/self_assignment.h — KGM-LOG-005 SELF_ASSIGNMENT.
//
// Spec trace: docs/spec/03-checkers.md (log category); docs/impl/0003
// T-42.
//
// v0 approach: syntactic self-assignment detection (T-06 def-use
// lineage; no dataflow needed):
//   - Binary `=` with a DeclRef LHS and an RHS that resolves (through
//     Unexposed/ParenExpr/Cast single-child wrappers) to a DeclRef
//     of the SAME name → SELF_ASSIGNMENT at the assignment.
//   - Compound ops (`+=`, `++`, read-modify-write) are NOT plain
//     self-assignment — skipped.
//   - MemberRef bases (`p.f = p.f`) and nested expression self-
//     references are v0-skipped (direct DeclRef only).
//
// Integrity 3 (syntactic identity proof — names match exactly),
// CWE-697 (incorrect comparison — closest family), impact Low,
// engine Dataflow. "selfassign" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class SelfAssignmentChecker final : public analysis::Checker {
 public:
  SelfAssignmentChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers