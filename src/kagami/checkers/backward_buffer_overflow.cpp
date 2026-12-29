// src/kagami/checkers/backward_buffer_overflow.cpp — KGM-BUF-002 implementation.

#include "checkers/backward_buffer_overflow.h"

#include "checkers/path_values.h"

namespace kagami::checkers {

BackwardBufferOverflowChecker::BackwardBufferOverflowChecker()
    : PathChecker("KGM-BUF-002", "BACKWARD_BUFFER_OVERFLOW", "buf", analysis::EngineKind::Symbolic,
                  3, analysis::Impact::High) {}

namespace {

void reportOverruns(engine::Context& context, const std::vector<Overrun>& found,
                    const analysis::Defect& base) {
  for (const Overrun& o : found) {
    if (o.kind != Overrun::Kind::Before)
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

void BackwardBufferOverflowChecker::onIndex(engine::Context& context,
                                            const engine::IndexEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

void BackwardBufferOverflowChecker::onDeref(engine::Context& context,
                                            const engine::DerefEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

void BackwardBufferOverflowChecker::onCall(engine::Context& context,
                                           const engine::CallEvent& event) {
  reportOverruns(context, overruns(context, event), defect(787));
}

} // namespace kagami::checkers
