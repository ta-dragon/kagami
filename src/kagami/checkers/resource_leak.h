// src/kagami/checkers/resource_leak.h — KGM-MEM-002 RESOURCE_LEAK.
//
// Spec trace: docs/spec/03-checkers.md (mem category); docs/impl/0003
// T-37.
//
// v0 approach: intra-procedural resource-handle tracking (statement-
// order walk, T-26 LEAK machinery applied to the resource family):
//   - f = fopen(...) / fd = open(...) → fresh resource token
//     ("resN", acquire site recorded); g = f → alias (same token);
//     g = anything else → reference dropped.
//   - fclose(p) / close(p) with p resolving to a token → that token
//     released (release through aliases works via ptrs propagation).
//   - End of function: every token never released → RESOURCE_LEAK
//     defect at the acquire site (reassignment leaves the old token
//     unreleased → reported).
//
// Partition: T-26 (LEAK) tracks the malloc heap family, T-37 the
// resource family (fopen/open + fclose/close) — a function holding
// both yields one defect per checker (pinned in tests).
//
// v0 limitations (documented, as T-26): statement-order walk (a
// release on ANY path clears the token; path-precise leak analysis
// lands with engine path states); releases through unresolvable
// expressions invisible. Integrity 2, CWE-404, impact Medium.
// "acquire"/"release"/"leak" events.

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

class ResourceLeakChecker final : public analysis::Checker {
 public:
  ResourceLeakChecker();

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const ir::Node& fn,
                                                analysis::AnalysisBudget& budget) override;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers