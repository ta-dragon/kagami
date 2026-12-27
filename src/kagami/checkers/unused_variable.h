// src/kagami/checkers/unused_variable.h — KGM-STY-001 UNUSED_VARIABLE (T-67).
//
// Spec trace: docs/spec/03-checkers.md §5 (KGM-STY-001);
// docs/spec/06-oss-parity.md §4 (Token/AST style pass);
// docs/impl/0003 T-67 (depends T-43).
//
// v0 approach: reuse the T-05 function symbol table and T-08 def-use walk.
//   - Only Storage::Local symbols are candidates; unused parameters remain
//     KGM-STY-002 and are not reported by this checker.
//   - A local is reported when the def-use chain contains no Use for its name.
//     Plain assignment LHS is a Def (not a read); compound assignment and
//     ordinary DeclRef reads count as uses. Shadowing first-wins and nested
//     function bodies retain the T-05/T-08 v0 limitations.
//   - This is a lint/AST pass: no CFG or symbolic budget is consumed, so it
//     also runs in build-independent scan mode. Integrity 1 and Low impact
//     reflect unresolved-ref/shadowing conservatism.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class UnusedVariableChecker final : public analysis::Checker {
 public:
  UnusedVariableChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers
