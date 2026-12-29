// src/kagami/checkers/uninit_scalar.h — KGM-UNINIT-001 UNINIT_SCALAR.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/review/0001
// R11.
//
// A read, on the path reaching it, of memory nothing has written: an automatic
// variable without initializer or a malloc'd block. The engine decides what
// counts as written; the three uninit checkers split the reads by the place:
// pointers go to UNINIT_PTR, other fields and elements to UNINIT_MEMBER, the
// rest here.

#pragma once

#include "checkers/path_checker.h"

#include <string>

namespace kagami::checkers {

enum class UninitPlace { Scalar, Pointer, Member };

UninitPlace uninitPlace(const engine::Context& context, const engine::UninitEvent& event);

/// Report `event` as `defect`; the note reads "<what> '<name>'".
void reportUninit(engine::Context& context, const engine::UninitEvent& event,
                  analysis::Defect defect, const std::string& what);

class UninitScalarChecker final : public PathChecker {
 public:
  UninitScalarChecker();
  void onUninitRead(engine::Context& context, const engine::UninitEvent& event) override;
};

} // namespace kagami::checkers
