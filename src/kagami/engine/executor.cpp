// src/kagami/engine/executor.cpp — variable-level view of one engine run.

#include "engine/executor.h"

#include "engine/path_engine.h"

#include <algorithm>

namespace kagami::engine {

namespace {

SymValue constant(long long bits, std::optional<midend::IntType> type) {
  SymValue v;
  v.kind = SymValue::Kind::Const;
  v.constVal = bits;
  v.type = type;
  // Above LLONG_MAX the bit pattern is not the value.
  const bool huge = type && !type->isSigned && type->width >= 64 && bits < 0;
  v.expr = huge ? std::to_string(static_cast<unsigned long long>(bits)) : std::to_string(bits);
  if (!huge)
    v.range = midend::rangeOf(bits);
  return v;
}

bool isOperator(const std::string& op) {
  return !op.empty() && std::string("+-*/%&|^<>=!").find(op.front()) != std::string::npos;
}

class Renderer {
 public:
  Renderer(const RunResult& r, const State& st) : r_(r), st_(st), u_(*r.universe) {}

  SymValue value(const Value& v, int depth = 0) const {
    switch (v.kind) {
    case Value::Kind::Int:
      return constant(v.bits, v.type);
    case Value::Kind::Null:
      return constant(0, std::nullopt);
    case Value::Kind::Addr:
    case Value::Kind::Aggregate:
      return symbolic(region(v.id));
    case Value::Kind::Sym:
      break;
    default:
      return symbolic("(uninitialised)");
    }
    const SymInfo& info = u_.sym(v.id);
    const auto token = r_.tokens.find(info.region);
    if (info.op == "alloc" && token != r_.tokens.end())
      return symbolic(token->second);
    SymValue out = symbolic(info.op);
    if (!info.args.empty() && depth < 8) {
      if (info.args.size() == 2 && isOperator(info.op)) {
        out.expr = "(" + value(info.args[0], depth + 1).expr + " " + info.op + " " +
                   value(info.args[1], depth + 1).expr + ")";
      } else {
        out.expr = "(" + info.op;
        for (const Value& a : info.args)
          out.expr += " " + value(a, depth + 1).expr;
        out.expr += ")";
      }
    }
    if (const Facts* f = st_.facts.find(v.id))
      out.range = f->range;
    return out;
  }

  std::string name(int decl) const {
    const auto it = r_.names.find(decl);
    return it == r_.names.end() ? std::to_string(decl) : it->second;
  }

 private:
  static SymValue symbolic(std::string expr) {
    SymValue v;
    v.expr = std::move(expr);
    return v;
  }

  std::string region(RegionId id) const {
    const auto token = r_.tokens.find(u_.rootOf(id));
    if (token != r_.tokens.end())
      return token->second;
    const Region& root = u_.get(u_.rootOf(id));
    return root.kind == RegionKind::Local || root.kind == RegionKind::Global ? "&" + name(root.key)
                                                                             : "(object)";
  }

  const RunResult& r_;
  const State& st_;
  const Universe& u_;
};

SymState variables(const RunResult& r, const State& st, const ir::Node& fn) {
  const Renderer render(r, st);
  SymState out;
  for (const ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty()) {
      SymValue v;
      v.expr = k->name;
      out[k->name] = v;
    }
  }
  const Universe& u = *r.universe;
  for (const auto& [region, value] : st.store) {
    const Region& g = u.get(region);
    if (value.kind == Value::Kind::Uninit)
      continue;
    if (g.kind == RegionKind::Local) {
      out[render.name(g.key)] = render.value(value);
    } else if (g.kind == RegionKind::Global) {
      out[g.key == RunResult::kReturnSlot ? "return" : render.name(g.key)] = render.value(value);
    } else if (g.kind == RegionKind::Field && u.get(g.parent).kind == RegionKind::This) {
      out["this->" + render.name(g.key)] = render.value(value);
    }
  }
  return out;
}

bool sameState(const SymState& a, const SymState& b) { return a == b; }

} // namespace

bool operator==(const SymValue& a, const SymValue& b) {
  return a.kind == b.kind && a.constVal == b.constVal && a.expr == b.expr;
}

ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget, const ExecutorOptions& options) {
  ExecResult out;
  if (cfg.blocks.empty() || fn.kind != ir::Node::Kind::Function)
    return out;

  RunOptions run;
  run.limits.statesPerBlock = options.maxPaths;
  run.limits.forks = options.maxPaths;
  run.budget = &budget;
  run.inlineCallees = options.interproc;
  run.keepExitStates = true;
  const RunResult r = engine::run(cfg, fn, {}, run);

  for (const State& st : r.exits) {
    PathState path{variables(r, st, fn)};
    const bool seen = std::any_of(out.paths.begin(), out.paths.end(),
                                  [&](const PathState& p) { return sameState(p.vars, path.vars); });
    if (seen)
      continue;
    const Universe& u = *r.universe;
    for (const auto& [region, object] : st.objects) {
      const auto token = r.tokens.find(region);
      if (token == r.tokens.end() || object.status == Object::Status::None)
        continue;
      HeapObject& heap = out.heap[token->second];
      heap.freed = heap.freed || object.status == Object::Status::Freed;
      for (const auto& [field, value] : st.store) {
        const Region& g = u.get(field);
        if (g.kind == RegionKind::Field && g.parent == region) {
          const Renderer render(r, st);
          heap.fields[render.name(g.key)] = render.value(value);
        }
      }
    }
    out.paths.push_back(std::move(path));
  }
  if (!out.paths.empty())
    out.finalState = out.paths.back().vars;
  out.steps = budget.stepsUsed;
  out.pathsExplored = r.states;
  out.budgetExhausted = r.budgetExhausted || budget.exhausted();
  out.truncated = r.truncated;
  out.integrity = out.budgetExhausted ? 1 : out.truncated ? 2 : r.forkedOnUnknown ? 3 : 4;
  return out;
}

} // namespace kagami::engine
