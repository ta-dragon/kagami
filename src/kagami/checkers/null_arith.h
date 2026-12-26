// src/kagami/checkers/null_arith.h — KGM-NUL-004 NULL_ARITH.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-25.
//
// v0 approach: intra-procedural 3-value pointer lattice
// (Unknown / Null / NonNull), walked in statement order (T-22
// machinery). Arithmetic sites:
//   - Binary + / - with a demonstrably-Null pointer operand;
//   - Unary ++ / -- on a demonstrably-Null pointer operand.
// Pointer state transitions and branch facts as in T-22 (p = 0 →
// Null; &x / malloc-family → NonNull; copy propagation; if (p) /
// p != 0 / p == 0 / !p set branch states; merge = equal keep /
// differ Unknown).
//
// Partition: T-22 reports derefs of null, T-25 reports arithmetic on
// null — a pointer hitting both yields one defect per checker at
// different locations. Integrity 3 (demonstrable null operand).
//
// Events: statement-order walk trace with a "nullarith" event.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class NullArithChecker final : public analysis::Checker {
 public:
  NullArithChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers