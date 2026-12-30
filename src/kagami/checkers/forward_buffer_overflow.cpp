// src/kagami/checkers/forward_buffer_overflow.cpp — KGM-BUF-001 implementation.

#include "checkers/forward_buffer_overflow.h"

#include "checkers/buffer_access.h"

namespace kagami::checkers {

ForwardBufferOverflowChecker::ForwardBufferOverflowChecker()
    : PathChecker("KGM-BUF-001", "FORWARD_BUFFER_OVERFLOW", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

namespace {

template <class Event>
void reportOne(engine::Context& context, const Event& event, const analysis::Defect& base) {
  const auto f = bufferFinding(context, event);
  if (f && f->kind == BufferFinding::Kind::After)
    reportBufferFinding(context, *f, base, "overflow");
}

} // namespace

void ForwardBufferOverflowChecker::onIndex(engine::Context& context,
                                           const engine::IndexEvent& event) {
  reportOne(context, event, defect(787));
}

void ForwardBufferOverflowChecker::onDeref(engine::Context& context,
                                           const engine::DerefEvent& event) {
  reportOne(context, event, defect(787));
}

void ForwardBufferOverflowChecker::onCall(engine::Context& context,
                                          const engine::CallEvent& event) {
  reportOne(context, event, defect(787));
}

} // namespace kagami::checkers
