// src/kagami/checkers/realloc_misuse.h — KGM-API-004 REALLOC_MISUSE.
//
// Spec trace: docs/spec/03-checkers.md; docs/impl/0003 T-92.
//
// `x = realloc(x, n)` where a failure leaves the old block without a pointer and
// the function goes on to return. LEAK is silent about that block.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class ReallocMisuseChecker final : public PathChecker {
 public:
  ReallocMisuseChecker();
  void onLeak(engine::Context& context, const engine::LeakEvent& event) override;
};

} // namespace kagami::checkers
