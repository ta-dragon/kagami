// src/kagami/checkers/buffer_contract.cpp

#include "checkers/buffer_contract.h"

#include "checkers/buffer_access.h"

namespace kagami::checkers {

namespace {

using Kind = BufferFinding::Kind;

template <class Event>
void reportOne(engine::Context& context, const Event& event, Kind kind,
               const analysis::Defect& base, const char* eventKind) {
  const auto f = bufferFinding(context, event);
  if (f && f->kind == kind)
    reportBufferFinding(context, *f, base, eventKind);
}

} // namespace

BufferSizeMismatchChecker::BufferSizeMismatchChecker()
    : PathChecker("KGM-BUF-004", "BUFFER_SIZE_MISMATCH", "buf", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void BufferSizeMismatchChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  reportOne(context, event, Kind::SizeArgument, defect(131), "size");
}

MissingNulTerminationChecker::MissingNulTerminationChecker()
    : PathChecker("KGM-BUF-005", "MISSING_NUL_TERMINATION", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

void MissingNulTerminationChecker::onCall(engine::Context& context,
                                          const engine::CallEvent& event) {
  reportOne(context, event, Kind::NoTerminator, defect(170), "read");
}

StrFuncMisuseChecker::StrFuncMisuseChecker()
    : PathChecker("KGM-BUF-006", "STR_FUNC_MISUSE", "buf", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void StrFuncMisuseChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  reportOne(context, event, Kind::Unbounded, defect(120), "unbounded");
}

AllocSizeMismatchChecker::AllocSizeMismatchChecker()
    : PathChecker("KGM-MEM-007", "ALLOC_SIZE_MISMATCH", "mem", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::High) {}

void AllocSizeMismatchChecker::onIndex(engine::Context& context, const engine::IndexEvent& event) {
  reportOne(context, event, Kind::AllocSize, defect(131), "size");
}

void AllocSizeMismatchChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  reportOne(context, event, Kind::AllocSize, defect(131), "size");
}

void AllocSizeMismatchChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  reportOne(context, event, Kind::AllocSize, defect(131), "size");
}

} // namespace kagami::checkers
