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
  r.defect.notes.push_back("pointer '" + event.name + "' from a null-returning callee, unchecked");
  r.sink = event.node;
  r.cause = result.source;
  r.eventKind = "deref";
  r.symbol = event.name;
  r.decls = event.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
