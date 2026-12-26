// src/kagami/checkers/null_returns.h — KGM-NUL-002 NULL_RETURNS.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/impl/0003
// T-23.
//
// v0 approach: taint walk over the caller. Functions registered via
// addNullReturnFunction() (the driver/test collects them from the TU:
// any function with a literal-0 return) taint pointers they are
// assigned to; a deref of a tainted pointer without an intervening
// NULL check (branch fact `if (p)` / `p != 0` clearing the then
// subtree; merge = union of branch taints) is a defect.
//
// Integrity 2 (the callee *may* return null — not proven). Events:
// statement-order walk trace with a "deref" event (T-20/21/22 scheme).

#pragma once

#include "analysis/checker.h"

#include <set>
#include <string>

namespace kagami::checkers {

class NullReturnsChecker final : public analysis::Checker {
 public:
  NullReturnsChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

  /// Register a function whose return may be null (name-keyed).
  void addNullReturnFunction(std::string name);

  const std::set<std::string>& nullReturnFunctions() const { return nullFns_; }

 private:
  analysis::CheckerMeta meta_;
  std::set<std::string> nullFns_;
};

} // namespace kagami::checkers