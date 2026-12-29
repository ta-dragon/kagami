// src/kagami/checkers/uninit_ptr.h — KGM-UNINIT-002 UNINIT_PTR.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/review/0001
// R11.
//
// A pointer that nothing has written is read (dereferenced, freed, passed or
// compared) on the path reaching the read. See uninit_scalar.h for the split.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class UninitPtrChecker final : public PathChecker {
 public:
  UninitPtrChecker();
  void onUninitRead(engine::Context& context, const engine::UninitEvent& event) override;
};

} // namespace kagami::checkers
