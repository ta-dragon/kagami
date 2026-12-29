// src/kagami/checkers/forward_buffer_overflow.cpp — KGM-BUF-001 implementation.

#include "checkers/forward_buffer_overflow.h"

#include "checkers/path_values.h"

namespace kagami::checkers {

ForwardBufferOverflowChecker::ForwardBufferOverflowChecker()
    : PathChecker("KGM-BUF-001", "FORWARD_BUFFER_OVERFLOW", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

namespace {

void reportOverruns(engine::Context& context, const std::vector<Overrun>& found,
                    const analysis::Defect& base) {
  for (const Overrun& o : found) {
    if (o.kind != Overrun::Kind::After)
      continue;
    engine::Context::Report r;
    r.defect = base;
    r.defect.notes.push_back(o.detail);
    r.sink = o.node;
    r.cause = o.cause;
    r.eventKind = "overflow";
    r.symbol = o.index;
    r.value = o.value;
    r.decls = o.decls;
    context.report(std::move(r));
  }
}

} // namespace

void ForwardBufferOverflowChecker::onIndex(engine::Context& context,
                                           const engine::IndexEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

void ForwardBufferOverflowChecker::onDeref(engine::Context& context,
                                           const engine::DerefEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

void ForwardBufferOverflowChecker::onCall(engine::Context& context,
                                          const engine::CallEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

} // namespace kagami::checkers
