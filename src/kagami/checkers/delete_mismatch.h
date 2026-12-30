// src/kagami/checkers/delete_mismatch.h — KGM-MEM-006 DELETE_MISMATCH.
//
// Spec trace: docs/spec/03-checkers.md; docs/impl/0003 T-92.
//
// An object released by another family of functions than the one that made it:
// malloc and delete, new and free, new[] and delete, fopen and pclose, ...

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class DeleteMismatchChecker final : public PathChecker {
 public:
  DeleteMismatchChecker();
  void onRelease(engine::Context& context, const engine::ReleaseEvent& event) override;
};

} // namespace kagami::checkers
