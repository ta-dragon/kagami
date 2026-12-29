// src/kagami/checkers/resource_leak.h — KGM-MEM-002 RESOURCE_LEAK.
//
// Spec trace: docs/spec/03-checkers.md (mem category); docs/review/0001 R08.
//
// A stream or descriptor (fopen, open, opendir, ...) still open, and not
// reachable by any caller, where a path leaves the function. Returning it,
// storing it where others see it, or handing it to unknown code transfers it.
// Reported where it was acquired. Heap memory is LEAK's.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class ResourceLeakChecker final : public PathChecker {
 public:
  ResourceLeakChecker();
  void onLeak(engine::Context& context, const engine::LeakEvent& event) override;
};

} // namespace kagami::checkers
