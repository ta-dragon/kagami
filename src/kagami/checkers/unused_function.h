// src/kagami/checkers/unused_function.h — KGM-STY-003 UNUSED_FUNCTION (T-67).
//
// Spec trace: docs/spec/03-checkers.md §5 (KGM-STY-003);
// docs/spec/06-oss-parity.md §3/§4/§12 (unusedFunction group);
// docs/impl/0003 T-67 (depends T-43).
//
// v0 approach: a whole-TU lint/reachability hook.
//   - Entry/exported functions are roots; static and anonymous-namespace
//     functions are candidates. The frontend records isEntry/isExported/
//     isInternal on Function IR nodes from libclang linkage information.
//   - DeclRef refId edges are resolved through tu.arena->node(refId). A
//     function-typed DeclRef fallback by name covers unresolved references.
//     Reachability is propagated from roots; unreachable internal functions
//     are returned as AnalysisResult rows in declaration order.
//   - Prototypes without a Compound body, nested Function bodies and
//     cross-TU/vtable reachability remain v0 limitations. The pass consumes
//     no symbolic budget and therefore works in scan mode.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UnusedFunctionChecker final : public analysis::Checker {
 public:
  UnusedFunctionChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node&,
                                                analysis::AnalysisBudget&) override;

  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers
