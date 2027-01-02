// src/kagami/checkers/null_returns.cpp — KGM-NUL-002 implementation.

#include "checkers/null_returns.h"

namespace kagami::checkers {

NullReturnsChecker::NullReturnsChecker()
    : PathChecker("KGM-NUL-002", "NULL_RETURNS", "null", analysis::EngineKind::Symbolic, 2,
                  analysis::Impact::High) {}

void NullReturnsChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  if (!event.pointer.isSym() || context.nullness(event.pointer) != engine::Nullness::Unknown)
    return;
  const engine::SymId origin = context.universe().sym(event.pointer.id).origin;
  if (!origin || context.nullness(engine::Value::sym(origin)) != engine::Nullness::Unknown)
    return;
  const engine::SymInfo& result = context.universe().sym(origin);
  if (!result.mayBeNull && !nullFns_.count(result.op))
    return;
  if (context.vouched(event.pointer) || context.vouched(engine::Value::sym(origin)))
    return;
  // A function that was given the pointer may be the check.
  if (context.handed(engine::Value::sym(origin)))
    return;
  engine::Context::Report r;
  r.defect = defect(476, "MEM03-C");
  const bool callback = result.source && result.source->kind == ir::Node::Kind::MemberRef;
  r.defect.notes.push_back(
      callback ? "function pointer '" + event.name +
                     "' is tested for null elsewhere and called here without a test"
               : "pointer '" + event.name + "' from a null-returning callee, unchecked");
  r.sink = event.node;
  r.cause = result.source;
  r.eventKind = "deref";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

void NullReturnsChecker::onUncheckedStore(engine::Context& context,
                                          const engine::UncheckedStoreEvent& event) {
  if (context.incomplete())
    return;
  const std::string what = event.name.empty() ? "an output parameter" : "'" + event.name + "'";
  engine::Context::Report r;
  r.defect = defect(476, "MEM03-C");
  r.defect.notes.push_back("allocation left in " + what +
                           " without a test, and the function reports success");
  r.sink = event.alloc;
  r.eventAt = event.node;
  r.eventKind = "escape";
  r.symbol = event.name;
  context.report(std::move(r));
}

} // namespace kagami::checkers
