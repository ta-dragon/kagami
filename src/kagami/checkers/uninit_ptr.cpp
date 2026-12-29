// src/kagami/checkers/uninit_ptr.cpp — KGM-UNINIT-002 implementation.

#include "checkers/uninit_ptr.h"

#include "checkers/uninit_scalar.h"

namespace kagami::checkers {

UninitPtrChecker::UninitPtrChecker()
    : PathChecker("KGM-UNINIT-002", "UNINIT_PTR", "uninit", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void UninitPtrChecker::onUninitRead(engine::Context& context, const engine::UninitEvent& event) {
  if (uninitPlace(context, event) == UninitPlace::Pointer)
    reportUninit(context, event, defect(457), "use of uninitialized pointer");
}

} // namespace kagami::checkers
