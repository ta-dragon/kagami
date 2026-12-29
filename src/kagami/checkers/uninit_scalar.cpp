// src/kagami/checkers/uninit_scalar.cpp — KGM-UNINIT-001 implementation.

#include "checkers/uninit_scalar.h"

namespace kagami::checkers {

UninitPlace uninitPlace(const engine::Context& context, const engine::UninitEvent& event) {
  if (event.type && event.type->isPointer)
    return UninitPlace::Pointer;
  const engine::RegionKind kind = context.universe().get(event.region).kind;
  const ir::Node* n = ir::stripWrappers(event.node);
  if (kind == engine::RegionKind::Field || kind == engine::RegionKind::Element ||
      (n && (n->kind == ir::Node::Kind::MemberRef || n->kind == ir::Node::Kind::ArraySubscript)))
    return UninitPlace::Member;
  return UninitPlace::Scalar;
}

void reportUninit(engine::Context& context, const engine::UninitEvent& event,
                  analysis::Defect defect, const std::string& what) {
  if (context.incomplete())
    return; // the statement that initialises it may be missing
  engine::Context::Report r;
  r.defect = std::move(defect);
  r.defect.notes.push_back(what + " '" + event.name + "'");
  r.sink = event.node;
  r.eventKind = "uninit";
  r.symbol = event.name;
  r.decls = event.decls;
  if (context.universe().rootKind(event.region) == engine::RegionKind::Heap)
    r.region = context.universe().rootOf(event.region);
  context.report(std::move(r));
}

UninitScalarChecker::UninitScalarChecker()
    : PathChecker("KGM-UNINIT-001", "UNINIT_SCALAR", "uninit", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void UninitScalarChecker::onUninitRead(engine::Context& context, const engine::UninitEvent& event) {
  if (uninitPlace(context, event) == UninitPlace::Scalar)
    reportUninit(context, event, defect(457), "read of uninitialized value");
}

} // namespace kagami::checkers
