// src/kagami/checkers/uninit_member.h — KGM-UNINIT-003 UNINIT_MEMBER.
//
// Spec trace: docs/spec/03-checkers.md (uninit category); docs/review/0001
// R11.
//
// A field or element of an aggregate that nothing has written is read on the
// path reaching the read. See uninit_scalar.h for the split.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class UninitMemberChecker final : public PathChecker {
 public:
  UninitMemberChecker();
  void onUninitRead(engine::Context& context, const engine::UninitEvent& event) override;
};

} // namespace kagami::checkers
