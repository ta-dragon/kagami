// src/kagami/engine/scope.cpp — code that runs without being called by name
// (T-100): destructors of local objects, and what an object is.

#include "engine/engine_impl.h"

#include <algorithm>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

/// Every variable named below `n`.
void named(const ir::Node& n, std::set<int>& out) {
  if (n.kind == K::DeclRef && n.declId >= 0)
    out.insert(n.declId);
  for (const ir::Node* k : n.kids) {
    if (k)
      named(*k, out);
  }
}

/// The variables given away with `std::move`.
void movedFrom(const ir::Node& n, std::set<int>& out) {
  if (n.kind == K::Call && !n.kids.empty()) {
    const ir::Node* callee = strip(n.kids.front());
    if (callee && callee->name == "move") {
      for (size_t i = 1; i < n.kids.size(); ++i) {
        if (n.kids[i])
          named(*n.kids[i], out);
      }
    }
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      movedFrom(*k, out);
  }
}

bool before(const ir::Node& a, const ir::Node& b) {
  return a.loc.line != b.loc.line ? a.loc.line < b.loc.line : a.loc.col < b.loc.col;
}

} // namespace

/// The variables declared in the body of `fn` itself whose class may have a
/// destructor: they live to the end of the function. One that was moved from
/// holds what the move left, which is not followed.
const std::vector<const ir::Node*>& Engine::scopedObjects(const ir::Node& fn) {
  const auto [slot, added] = scoped_.try_emplace(&fn);
  if (!added || !options_.program || fn.kids.empty() || !fn.kids.back() ||
      fn.kids.back()->kind != K::Compound)
    return slot->second;
  std::set<int> moved;
  movedFrom(*fn.kids.back(), moved);
  for (const ir::Node* statement : fn.kids.back()->kids) {
    if (!statement || statement->kind != K::DeclStmt)
      continue;
    for (const ir::Node* var : statement->kids) {
      if (var && var->kind == K::Var && var->declId >= 0 && !var->hasStaticStorage &&
          isRecordType(var->type) && !moved.count(var->declId) &&
          options_.program->destructorOf(var->type, true))
        slot->second.push_back(var);
    }
  }
  return slot->second;
}

std::vector<State> Engine::leaveScope(Frame& f, State st, const ir::Node* at) {
  std::vector<State> states;
  states.push_back(std::move(st));
  const std::vector<const ir::Node*>& objects = scopedObjects(*f.fn);
  if (objects.empty())
    return states;
  // What `return` names may be the object itself, moved out of the function.
  std::set<int> returned;
  const ir::Type* type = f.fn->type ? f.fn->type->returnType : nullptr;
  if (at && isRecordType(type))
    named(*at, returned);
  for (auto var = objects.rbegin(); var != objects.rend(); ++var) {
    if ((at && !before(**var, *at)) || returned.count((*var)->declId))
      continue;
    const ir::Node* destructor = options_.program->destructorOf((*var)->type, true);
    const RegionId self = u_.region(RegionKind::Local, 0, (*var)->declId);
    std::vector<State> next;
    for (State& s : states) {
      if (auto ran = exploreCall(s, *var, *destructor, {}, {}, self)) {
        for (Out& o : *ran)
          next.push_back(std::move(o.state));
      } else {
        next.push_back(std::move(s));
      }
    }
    states = std::move(next);
    if (states.size() > options_.limits.forks) {
      states.erase(states.begin() + options_.limits.forks, states.end());
      truncate();
    }
  }
  return states;
}

void Engine::noteCreated(RegionId region, const ir::Type* type) {
  if (region && isRecordType(type))
    created_[region] = Program::recordName(type);
}

RegionId Engine::madeTemporary(RegionId reference, const ir::Node* init) {
  while (init && init->kids.size() == 1 &&
         (init->kind == K::Unexposed || init->kind == K::Cast || init->kind == K::ParenExpr))
    init = init->kids.front();
  // A constructor's call names no function; what one returns may be a reference.
  if (!init || init->kind != K::Call || !isRecordType(init->type) ||
      (!init->kids.empty() && isFunctionName(strip(init->kids.front()))))
    return 0;
  const RegionId object = u_.region(RegionKind::Local, reference, -16 - init->id);
  noteCreated(object, init->type);
  return object;
}

/// What `new` made, or a variable of class type: the class of the object is
/// then known, and with it the body a virtual call reaches.
std::string Engine::dynamicType(RegionId region) const {
  if (const auto it = created_.find(region); it != created_.end())
    return it->second;
  const Region& r = u_.get(region);
  if (r.kind != RegionKind::Local || r.parent)
    return {};
  const auto decl = decls_.find(r.key);
  if (decl == decls_.end() || !isRecordType(decl->second->type))
    return {};
  return Program::recordName(decl->second->type);
}

} // namespace kagami::engine
