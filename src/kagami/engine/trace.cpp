// src/kagami/engine/trace.cpp — reports and their event traces.
//
// A trace is the causal part of the one path that reached the sink: the
// writes that fed the values involved, the allocations and releases of the
// object, and the branches that decided whether those happened.

#include "engine/engine_impl.h"

#include "analysis/anchor.h"

#include <algorithm>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

analysis::SourceLocation location(const ir::Node* n) {
  analysis::SourceLocation out;
  if (n) {
    out.file = n->loc.file;
    out.line = static_cast<int>(n->loc.line);
    out.column = static_cast<int>(n->loc.col);
  }
  return out;
}

} // namespace

std::string exprText(const ir::Node* n) {
  n = strip(n);
  if (!n)
    return {};
  const auto kid = [&](size_t i) {
    return i < n->kids.size() ? exprText(n->kids[i]) : std::string();
  };
  switch (n->kind) {
  case K::DeclRef:
  case K::Var:
    return n->name;
  case K::MemberRef: {
    if (n->kids.empty())
      return n->name;
    const std::string base = kid(0);
    if (base == "this")
      return n->name;
    return base + (isPointerType(typeOf(n->kids[0])) ? "->" : ".") + n->name;
  }
  case K::ArraySubscript:
    return kid(0) + "[" + kid(1) + "]";
  case K::Unary: {
    const bool postfix = (n->opSpelling == "++" || n->opSpelling == "--") && !isPrefix(*n);
    return postfix ? kid(0) + n->opSpelling : n->opSpelling + kid(0);
  }
  case K::Binary:
    return kid(0) + " " + n->opSpelling + " " + kid(1);
  case K::Call:
    return kid(0) + "()";
  case K::Cast:
    return n->kids.empty() ? std::string() : exprText(n->kids.back());
  case K::IntegerLiteral:
  case K::CharacterLiteral:
  case K::StringLiteral:
  case K::BoolLiteral:
    return n->stringValue;
  case K::NullLiteral:
    return "nullptr";
  default:
    return n->name == "CXXThisExpr" ? "this" : n->name;
  }
}

void Engine::declRefs(const ir::Node* n, std::vector<int>& out) const {
  if (!n)
    return;
  if ((n->kind == K::DeclRef || n->kind == K::Var) && n->declId >= 0 && names_.count(n->declId) &&
      !contains(out, n->declId))
    out.push_back(n->declId);
  for (const ir::Node* k : n->kids)
    declRefs(k, out);
}

std::string Engine::nameOf(int decl) const {
  const auto it = names_.find(decl);
  return it == names_.end() ? std::string() : it->second;
}

const ir::Node* Engine::parentOf(const ir::Node* n) {
  for (; parented_ < explored_.size(); ++parented_) {
    std::vector<const ir::Node*> todo{explored_[parented_]};
    while (!todo.empty()) {
      const ir::Node* p = todo.back();
      todo.pop_back();
      for (const ir::Node* k : p->kids) {
        if (k && parents_.emplace(k, p).second)
          todo.push_back(k);
      }
    }
  }
  const auto it = parents_.find(n);
  return it == parents_.end() ? nullptr : it->second;
}

const ir::Node* Engine::functionOf(const ir::Node* n) {
  while (n && n->kind != K::Function)
    n = parentOf(n);
  return n;
}

void Engine::record(State& st, PathEvent e) {
  e.prev = st.lastEvent;
  st.lastEvent = static_cast<std::int32_t>(events_.size());
  events_.push_back(std::move(e));
}

std::vector<analysis::DefectEvent> Engine::trace(const State& st, const Context::Report& r) {
  std::vector<const PathEvent*> path;
  for (std::int32_t i = st.lastEvent; i >= 0; i = events_[i].prev)
    path.push_back(&events_[i]);
  std::reverse(path.begin(), path.end());

  // Backwards: which writes, releases and allocations fed the sink?
  std::set<int> wanted(r.decls.begin(), r.decls.end()), seen = wanted;
  std::set<RegionId> objects;
  if (r.region)
    objects.insert(r.region);
  std::vector<bool> keep(path.size(), false);
  const auto want = [&](const std::vector<int>& decls) {
    wanted.insert(decls.begin(), decls.end());
    seen.insert(decls.begin(), decls.end());
  };
  // Calls whose result feeds a kept step: what they return does too.
  std::unordered_set<const ir::Node*> results;
  const std::function<void(const ir::Node*)> resultsIn = [&](const ir::Node* n) {
    if (!n)
      return;
    if (n->kind == K::Call)
      results.insert(n);
    for (const ir::Node* k : n->kids)
      resultsIn(k);
  };
  resultsIn(r.sink);
  for (size_t i = path.size(); i-- > 0;) {
    const PathEvent& e = *path[i];
    if (e.kind == PathEvent::Kind::Branch || e.kind == PathEvent::Kind::Call)
      continue;
    if (e.kind == PathEvent::Kind::Return) {
      if (results.count(e.stmt)) {
        keep[i] = true; // marks the call; not an event of its own
        want(e.sources);
        resultsIn(e.node);
      }
      continue;
    }
    if (e.kind == PathEvent::Kind::Decl) { // only an uninitialised read cares
      keep[i] = r.eventKind == "uninit" && seen.count(e.target) != 0;
      continue;
    }
    const bool object = e.region && objects.count(e.region);
    const bool variable = e.target >= 0 && wanted.count(e.target);
    if (e.kind == PathEvent::Kind::Free || e.kind == PathEvent::Kind::Escape) {
      if (!object && !(variable && !e.region))
        continue;
    } else if (!object && !variable) {
      continue;
    }
    keep[i] = true;
    if (variable && !e.accumulates)
      wanted.erase(e.target);
    want(e.sources);
    resultsIn(e.node);
    if (e.region)
      objects.insert(e.region);
  }

  // The calls the sink is in, and those in which something was kept.
  std::vector<size_t> open;
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i]->kind == PathEvent::Kind::Call) {
      open.push_back(i);
    } else if (path[i]->kind == PathEvent::Kind::Return && !open.empty()) {
      const size_t call = open.back();
      open.pop_back();
      for (size_t k = call + 1; k <= i && !keep[call]; ++k)
        keep[call] = keep[k];
    }
  }
  for (const size_t call : open)
    keep[call] = true;

  // Branches: those about the values involved, and those that decided
  // whether a kept step or the sink was reached.
  std::unordered_set<const ir::Node*> enclosing;
  const auto mark = [&](const ir::Node* n) {
    for (; n && enclosing.insert(n).second; n = parentOf(n)) {
    }
  };
  mark(r.sink);
  mark(r.eventAt);
  for (size_t i = 0; i < path.size(); ++i) {
    if (keep[i])
      mark(path[i]->node);
  }
  for (size_t i = 0; i < path.size(); ++i) {
    const PathEvent& e = *path[i];
    if (e.kind != PathEvent::Kind::Branch)
      continue;
    if (e.stmt && enclosing.count(e.stmt) && e.node != r.sink) {
      keep[i] = true;
      continue;
    }
    if (e.node == r.sink)
      continue;
    std::vector<int> refs;
    declRefs(e.stmt ? e.stmt : e.node, refs);
    keep[i] = std::any_of(refs.begin(), refs.end(), [&](int d) { return seen.count(d) != 0; });
  }

  std::vector<analysis::DefectEvent> out;
  std::set<RegionId> allocated;
  for (size_t i = 0; i < path.size(); ++i) {
    if (!keep[i] || path[i]->kind == PathEvent::Kind::Return)
      continue;
    const PathEvent& e = *path[i];
    analysis::DefectEvent d;
    d.loc = location(e.node);
    switch (e.kind) {
    case PathEvent::Kind::Call:
      d.kind = "call";
      d.symbol = e.text;
      break;
    case PathEvent::Kind::Branch:
      d.kind = "branch";
      d.condition = e.text;
      d.hasTaken = true;
      d.taken = e.taken;
      d.symbol = e.sources.empty() ? "" : nameOf(e.sources.front());
      break;
    case PathEvent::Kind::Alloc:
      d.kind = allocationKind(st, e.region);
      d.symbol = nameOf(e.target);
      d.value = u_.get(e.region).kind == RegionKind::Heap ? tokens_[e.region] : "";
      allocated.insert(e.region);
      break;
    case PathEvent::Kind::Free:
      d.kind = "free";
      d.symbol = e.text;
      d.value = tokens_.count(e.region) ? tokens_[e.region] : "";
      break;
    case PathEvent::Kind::Source:
    case PathEvent::Kind::Flow:
      d.kind = e.kind == PathEvent::Kind::Source ? "source" : "flow";
      d.symbol = nameOf(e.target);
      break;
    case PathEvent::Kind::Decl:
      d.kind = "decl";
      d.symbol = nameOf(e.target);
      break;
    case PathEvent::Kind::Escape:
      d.kind = "escape";
      d.symbol = nameOf(e.target);
      break;
    default:
      d.kind = "assign";
      d.symbol = e.target >= 0 ? nameOf(e.target) : e.text;
      d.value = e.region && tokens_.count(e.region) ? tokens_[e.region] : e.text;
      break;
    }
    // A loop repeats its condition; the repetition says nothing new.
    if (!out.empty() && out.back().kind == d.kind && d.kind == "branch" &&
        out.back().loc.line == d.loc.line && out.back().loc.column == d.loc.column &&
        out.back().taken == d.taken)
      continue;
    out.push_back(std::move(d));
  }
  // Iterations that were run through: the first and the last say what happened.
  using Step = std::tuple<std::string, std::string, int, int, bool>;
  const auto stepOf = [](const analysis::DefectEvent& d) {
    return Step{d.kind, d.loc.file, d.loc.line, d.loc.column, d.taken};
  };
  std::map<Step, std::pair<size_t, size_t>> ends; // first and last occurrence
  for (size_t i = 0; i < out.size(); ++i)
    ends.try_emplace(stepOf(out[i]), i, i).first->second.second = i;
  std::vector<analysis::DefectEvent> once;
  for (size_t i = 0; i < out.size(); ++i) {
    const auto& [first, last] = ends[stepOf(out[i])];
    if (i == first || i == last)
      once.push_back(std::move(out[i]));
  }
  out = std::move(once);
  // An allocation that was never stored (discarded, returned directly).
  if (r.region && u_.get(r.region).kind == RegionKind::Heap && !allocated.count(r.region)) {
    if (const Object* o = st.objects.find(r.region); o && o->allocNode) {
      analysis::DefectEvent d;
      d.kind = allocationKind(st, r.region);
      d.value = tokens_[r.region];
      d.loc = location(o->allocNode);
      out.insert(out.begin(), std::move(d));
    }
  }

  // Input that no kept step shows: a returned pointer, or a parameter of main.
  if (r.origin && std::none_of(out.begin(), out.end(), [&](const analysis::DefectEvent& e) {
        return e.kind == "source";
      })) {
    analysis::DefectEvent d;
    d.kind = "source";
    d.symbol = r.origin->kind == K::Call && !r.origin->kids.empty() ? exprText(r.origin->kids[0])
                                                                    : exprText(r.origin);
    d.loc = location(r.origin);
    out.insert(out.begin(), std::move(d));
  }
  out.insert(out.begin(), r.before.begin(), r.before.end());

  analysis::DefectEvent sink;
  sink.kind = r.eventKind;
  sink.symbol = r.symbol;
  sink.value = r.value;
  sink.loc = location(r.eventAt ? r.eventAt : r.sink);
  out.push_back(std::move(sink));
  for (size_t i = 0; i < out.size(); ++i)
    out[i].seq = static_cast<int>(i);
  return out;
}

void Engine::report(const State& st, size_t checker, Context::Report r) {
  if (!r.sink)
    return;
  const ir::Node* owner = functionOf(r.sink);
  if (!owner)
    owner = frame_->fn;
  analysis::Defect d = r.defect;
  d.location = location(r.sink);
  d.function = owner->name;
  d.events = trace(st, r);

  // The variable the sink computes, for the fingerprint anchor.
  const ir::Node* target = nullptr;
  for (const ir::Node* p = parentOf(r.sink); p && !target; p = parentOf(p)) {
    if (p->kind == K::Var || (p->kind == K::Binary && isAssignOp(p->opSpelling)))
      target = p;
  }
  d.sinkAnchor = analysis::sinkAnchorOf(*r.sink, target);

  const std::pair<int, int> key{r.sink->id, r.cause ? r.cause->id : -1};
  std::vector<analysis::Defect>& found = result_.defects[checker];
  const auto [it, added] = reported_[checker].emplace(key, found.size());
  if (added) {
    found.push_back(std::move(d));
    result_.sites[checker].push_back({key.first, key.second, owner, inCondition_});
  } else if (d.events.size() < found[it->second].events.size()) {
    found[it->second] = std::move(d); // the shortest path explains it best
  }
}

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------

const State& Context::state() const { return *state_; }
const Universe& Context::universe() const { return engine_->u_; }
const ir::Node& Context::function() const { return *engine_->frame_->fn; }
bool Context::incomplete() const { return engine_->options_.incomplete; }
// What a callee's test established is not something to report on.
Nullness Context::nullness(const Value& v) const {
  const Nullness n = engine_->nullness(*state_, v);
  const Facts* f = facts(v);
  if (n == Nullness::Null && ((f && f->assumed) || engine_->heard(*state_, v)))
    return Nullness::Unknown;
  return n;
}
std::optional<midend::IntRange> Context::range(const Value& v) const {
  const auto entry = engine_->heard(*state_, v);
  const Facts* f = facts(v);
  if (entry || (f && f->assumed)) {
    if (const auto known = knownRange(v))
      return known;
    const auto type = engine_->intTypeOfValue(v);
    return type ? std::optional<midend::IntRange>(midend::typeRange(*type)) : std::nullopt;
  }
  return engine_->range(*state_, v);
}
std::optional<midend::IntRange> Context::knownRange(const Value& v) const {
  std::optional<midend::IntRange> seen;
  if (const auto entry = engine_->heard(*state_, v))
    seen = entry->assumed ? entry->seen : entry->range;
  else if (const Facts* f = facts(v); f && f->assumed)
    seen = f->seen;
  else
    return engine_->knownRange(*state_, v);
  // A test is no evidence, but the value stays inside what it lets through:
  // `if (i < 4) v[i]` in a callee called with an `i` up to 255.
  const auto now = engine_->knownRange(*state_, v);
  const auto type = engine_->intTypeOfValue(v);
  if (seen && now && type) {
    const auto all = midend::typeRange(*type);
    if (seen->lo != all.lo)
      seen->lo = std::max(seen->lo, now->lo);
    if (seen->hi != all.hi)
      seen->hi = std::min(seen->hi, now->hi);
  }
  return seen;
}
std::optional<midend::IntRange> Context::testedRange(const Value& v) const {
  return engine_->knownRange(*state_, v);
}
bool Context::vouched(const Value& v) const {
  const Facts* f = facts(v);
  return f && f->vouched && engine_->inCallee();
}
std::optional<midend::IntType> Context::intType(const Value& v) const {
  return engine_->intTypeOfValue(v);
}
std::string Context::targetName(const ir::Node& node) const {
  for (const ir::Node* p = engine_->parentOf(&node); p; p = engine_->parentOf(p)) {
    if (p->kind == K::Var)
      return p->name;
    if (p->kind == K::Binary && isAssignOp(p->opSpelling) && !p->kids.empty())
      return exprText(p->kids.front());
  }
  return {};
}
const Facts* Context::facts(const Value& v) const {
  return v.isSym() ? state_->facts.find(v.id) : nullptr;
}
const Object* Context::objectAt(RegionId region) const {
  return region ? state_->objects.find(engine_->u_.rootOf(region)) : nullptr;
}
std::string Context::token(RegionId region) const {
  const auto it = engine_->tokens_.find(region);
  return it == engine_->tokens_.end() ? std::string() : it->second;
}
bool Context::handed(const Value& v) const {
  const Facts* f = facts(v);
  return f && f->handed;
}
void Context::report(Report r) {
  if (!state_->doubtful)
    engine_->report(*state_, checker_, std::move(r));
}

} // namespace kagami::engine
