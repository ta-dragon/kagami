// src/kagami/engine/summary.cpp — which functions of a TU may return null.
//
// Each candidate is explored for its own returns only. The set only grows, and
// a function is explored again only when something it calls joined the set, so
// recursion terminates.

#include "engine/engine_impl.h"
#include "engine/wrappers.h"

namespace kagami::engine {

namespace {

class Returns final : public Hooks {
 public:
  Returns(WrapperFacts& facts, const ir::Node& fn) : facts_(facts), fn_(fn) {}
  bool mayBeNull = false;
  void onReturn(Context& context, const ReturnEvent& event) override {
    // A precondition's null is not one the callers have to expect (T-95).
    if (facts_.precondition(fn_, event.node))
      return;
    const Nullness n = context.nullness(event.value);
    if (n == Nullness::Null) {
      mayBeNull = true;
    } else if (n == Nullness::Unknown && event.value.isSym()) {
      const SymId origin = context.universe().sym(event.value.id).origin;
      if (origin && context.universe().sym(origin).mayBeNull &&
          context.nullness(Value::sym(origin)) == Nullness::Unknown)
        mayBeNull = true;
    }
  }

 private:
  WrapperFacts& facts_;
  const ir::Node& fn_;
};

void referenced(const ir::Node& n, std::set<int>& out) {
  if (n.kind == ir::Node::Kind::DeclRef && n.declId >= 0)
    out.insert(n.declId);
  for (const ir::Node* k : n.kids) {
    if (k)
      referenced(*k, out);
  }
}

} // namespace

std::set<int> nullReturningFunctions(const std::vector<ir::Node*>& fns, const RunOptions& options) {
  struct Candidate {
    ir::Node* fn;
    std::set<int> uses;
  };
  std::vector<Candidate> todo;
  for (ir::Node* fn : fns) {
    if (!fn || fn->declId < 0 || !fn->type || !isPointerType(fn->type->returnType))
      continue;
    todo.push_back({fn, {}});
    referenced(*fn, todo.back().uses);
  }
  WrapperFacts facts(options.tu);
  // What the unit itself tests for null may be null (T-111).
  std::set<int> out = facts.nullableByUse();
  RunOptions run = options;
  run.budget = nullptr; // the limits of one function bound each exploration
  run.nullReturners = &out;
  run.facts = &facts;
  std::set<int> added;
  for (bool first = true; first || !added.empty(); first = false) {
    std::set<int> next;
    for (const Candidate& c : todo) {
      const bool affected =
          std::any_of(added.begin(), added.end(), [&](int d) { return c.uses.count(d) != 0; });
      if (out.count(c.fn->declId) || (!first && !affected))
        continue;
      const auto cfg = midend::buildCfg(c.fn);
      if (!cfg)
        continue;
      Returns hook(facts, *c.fn);
      engine::run(*cfg, *c.fn, {&hook}, run);
      if (hook.mayBeNull) {
        out.insert(c.fn->declId);
        next.insert(c.fn->declId);
      }
    }
    added = std::move(next);
  }
  return out;
}

} // namespace kagami::engine
