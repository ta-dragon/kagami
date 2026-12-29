// src/kagami/checkers/leak.h — KGM-MEM-001 LEAK.
//
// Spec trace: docs/spec/03-checkers.md; docs/review/0001 R02, R10.
//
// Heap memory still allocated, and not reachable by any caller, where a path
// leaves the function. Reported at the allocation. Files are RESOURCE_LEAK's.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class LeakChecker final : public PathChecker {
 public:
  LeakChecker();
  void onLeak(engine::Context& context, const engine::LeakEvent& event) override;
};

} // namespace kagami::checkers
