// src/kagami/checkers/uninit_member.cpp — KGM-UNINIT-003
// implementation.

#include "checkers/uninit_member.h"

#include "checkers/uninit_scalar.h"

namespace kagami::checkers {

UninitMemberChecker::UninitMemberChecker()
    : PathChecker("KGM-UNINIT-003", "UNINIT_MEMBER", "uninit", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void UninitMemberChecker::onUninitRead(engine::Context& context, const engine::UninitEvent& event) {
  if (uninitPlace(context, event) == UninitPlace::Member)
    reportUninit(context, event, defect(457), "read of uninitialized member");
}

} // namespace kagami::checkers
