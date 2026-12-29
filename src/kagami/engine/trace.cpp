// src/kagami/engine/trace.cpp — reports and their event traces.
//
// A trace is the causal part of the one path that reached the sink: the
// writes that fed the values involved, the allocations and releases of the
// object, and the branches that decided whether those happened.

#include "engine/engine_impl.h"

#include "analysis/anchor.h"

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
  if (parents_.empty()) {
    std::vector<const ir::Node*> todo{&fn_};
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

void Engine::record(State& st, PathEvent e) {
  if (inlineDepth_ > 0)
    return;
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
  for (size_t i = path.size(); i-- > 0;) {
    const PathEvent& e = *path[i];
    if (e.kind == PathEvent::Kind::Branch)
      continue;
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
    if (e.region)
      objects.insert(e.region);
  }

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
    if (!keep[i])
      continue;
    const PathEvent& e = *path[i];
    analysis::DefectEvent d;
    d.loc = location(e.node);
    switch (e.kind) {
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
  if (inlineDepth_ > 0 || !r.sink)
    return;
  analysis::Defect d = r.defect;
  d.location = location(r.sink);
  d.function = fn_.name;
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
  if (added)
    found.push_back(std::move(d));
  else if (d.events.size() < found[it->second].events.size())
    found[it->second] = std::move(d); // the shortest path explains it best
}

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------

const State& Context::state() const { return *state_; }
const Universe& Context::universe() const { return engine_->u_; }
const ir::Node& Context::function() const { return engine_->fn_; }
bool Context::incomplete() const { return engine_->options_.incomplete; }
Nullness Context::nullness(const Value& v) const { return engine_->nullness(*state_, v); }
std::optional<midend::IntRange> Context::range(const Value& v) const {
  return engine_->range(*state_, v);
}
std::optional<midend::IntRange> Context::knownRange(const Value& v) const {
  return engine_->knownRange(*state_, v);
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
void Context::report(Report r) { engine_->report(*state_, checker_, std::move(r)); }

} // namespace kagami::engine
