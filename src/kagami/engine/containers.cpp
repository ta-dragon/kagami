// src/kagami/engine/containers.cpp — values kept in a standard container
// (T-100).
//
// A container is not followed element by element. While everything put into it
// is known to be one and the same value, any element read from it is that
// value: `v.push_back(p); ... v[i]`, `m[0] = p; m[1] = p; ... m[k]`. Two
// different values, or anything that may change an element some other way (an
// iterator, a method not listed here, code that is not looked into) makes its
// elements unknown. Two places inside the container's region hold this: the
// value, and the mark that nothing else is in it.

#include "engine/engine_impl.h"

#include <set>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

constexpr midend::IntType kMark{32, true, false};

// Keys of Field regions that no declaration has.
constexpr int kElement = -7, kComplete = -8;

/// The unqualified name of the standard class `type` is, or "".
std::string standardClass(const ir::Type* type) {
  if (!type || type->canonicalKind != ir::Type::Kind::Record)
    return {};
  while (type->base)
    type = type->base;
  std::string name = type->spelling.substr(0, type->spelling.find('<'));
  if (name.rfind("const ", 0) == 0)
    name.erase(0, 6);
  if (name.rfind("std::", 0) != 0)
    return {};
  return name.substr(name.rfind("::") + 2);
}

/// The method of `object` that `n` calls, or "".
std::string methodOf(const ir::Node* n, int object) {
  n = strip(n);
  if (!n || n->kind != K::Call || n->kids.empty())
    return {};
  const ir::Node* callee = strip(n->kids.front());
  if (!callee || callee->kind != K::MemberRef || callee->kids.empty())
    return {};
  const ir::Node* base = strip(callee->kids.front());
  return base && base->kind == K::DeclRef && base->declId == object ? callee->method : "";
}

/// An iterator that only says where to insert.
bool position(const ir::Node* n) {
  while (n && n->kids.size() == 1 && n->kind != K::Call)
    n = n->kids.front();
  // A conversion of one iterator type into another.
  while (n && n->kind == K::Call && n->kids.size() == 1 &&
         strip(n->kids.front())->kind != K::MemberRef)
    n = strip(n->kids.front());
  if (!n || n->kind != K::Call || n->kids.size() != 1)
    return false;
  const ir::Node* callee = strip(n->kids.front());
  return callee && callee->kind == K::MemberRef &&
         (callee->method == "begin" || callee->method == "end" || callee->method == "cbegin" ||
          callee->method == "cend");
}

} // namespace

bool isContainerType(const ir::Type* type) {
  static const std::set<std::string> names = {"vector", "list",  "forward_list",  "deque",
                                              "map",    "stack", "unordered_map", "queue"};
  return names.count(standardClass(type)) != 0;
}

bool Engine::isElementPlace(const Region& r) const {
  return r.kind == RegionKind::Field && r.key == kElement;
}

void Engine::emptyContainer(State& st, RegionId container) {
  st.store.erase(u_.region(RegionKind::Field, container, kElement));
  st.store[u_.region(RegionKind::Field, container, kComplete)] = Value::integer(1, kMark);
}

void Engine::spoilContainer(State& st, RegionId container) {
  st.store.erase(u_.region(RegionKind::Field, container, kElement));
  st.store.erase(u_.region(RegionKind::Field, container, kComplete));
}

void Engine::putElement(State& st, RegionId container, const Value& v) {
  escape(st, v); // the container keeps it
  if (!st.store.find(u_.region(RegionKind::Field, container, kComplete)))
    return;
  const RegionId element = u_.region(RegionKind::Field, container, kElement);
  const Value* was = st.store.find(element);
  const bool other = was && (was->kind != v.kind || was->id != v.id || was->bits != v.bits);
  if (v.kind == Value::Kind::Aggregate || v.kind == Value::Kind::Uninit || other)
    spoilContainer(st, container);
  else
    st.store[element] = v;
}

Value Engine::element(State& st, RegionId container, const ir::Node* read) {
  const Value* v = container && st.store.find(u_.region(RegionKind::Field, container, kComplete))
                       ? st.store.find(u_.region(RegionKind::Field, container, kElement))
                       : nullptr;
  return v ? *v : fresh(exprText(read), read->type);
}

/// `c[i]`: the place that stands for every element.
Places Engine::elementPlace(State st, const ir::Node* n, const ir::Node* container,
                            const ir::Node* index) {
  Places out;
  for (Out& i : eval(std::move(st), index)) {
    for (PlaceOut& p : place(std::move(i.state), container, true)) {
      Place element;
      element.type = n->type;
      element.name = exprText(n);
      if (p.place.region)
        element.region = u_.region(RegionKind::Field, p.place.region, kElement);
      out.push_back({std::move(p.state), std::move(element)});
    }
  }
  cap(out);
  return out;
}

/// A method of a standard container. Nothing: it is not one of those known
/// here, the elements are unknown from now on, and the call is like any other.
std::optional<Outs> Engine::containerCall(State& st, const ir::Node* n, const ir::Node* callee) {
  const ir::Node* base = callee->kids.front();
  const std::string& method = callee->method;
  const size_t args = n->kids.size() - 1;
  const bool adds =
      (args == 1 && (method == "push_back" || method == "push_front" || method == "push" ||
                     method == "emplace_back" || method == "emplace_front")) ||
      ((args == 2 || args == 3) && method == "insert" && position(n->kids[1])) ||
      (args == 2 && method == "assign");
  const bool reads = method == "front" || method == "back" || method == "top" || method == "at";
  const bool looks = method == "size" || method == "empty" || method == "capacity" ||
                     method == "max_size" || method == "length" || method == "count" ||
                     method == "reserve" || method == "shrink_to_fit" || method == "clear";

  Places objects;
  if (isPointerType(typeOf(base))) {
    for (Out& o : eval(std::move(st), base)) {
      if (!deref(o.state, o.value, callee, base))
        continue;
      Place p;
      p.region = targetOf(o.value);
      objects.push_back({std::move(o.state), std::move(p)});
    }
  } else {
    objects = place(std::move(st), base, true);
  }
  if (!adds && !reads && !looks) {
    // The object is evaluated again by the call itself.
    st = objects.empty() ? State{} : std::move(objects.front().state);
    if (!objects.empty() && objects.front().place.region)
      spoilContainer(st, objects.front().place.region);
    return std::nullopt;
  }

  Outs out;
  for (PlaceOut& object : objects) {
    const RegionId self = object.place.region;
    // The arguments that are values; a position is only an iterator.
    Outs paths;
    paths.push_back({std::move(object.state), Value{}});
    const size_t first = method == "insert" ? 2 : 1;
    std::vector<Value> values;
    for (size_t i = first; i < n->kids.size(); ++i) {
      Outs next;
      for (Out& p : paths) {
        for (Out& o : eval(std::move(p.state), n->kids[i]))
          next.push_back(std::move(o));
      }
      paths = std::move(next);
      cap(paths);
      if (!paths.empty())
        values.push_back(paths.front().value);
    }
    for (Out& p : paths) {
      State& s = p.state;
      emit(s, &Hooks::onCall, CallEvent{n, "." + method, values});
      Value result;
      if (adds) {
        if (method == "assign")
          emptyContainer(s, self);
        if (self)
          putElement(s, self, p.value);
        result = fresh(method, n->type);
      } else if (reads) {
        result = element(s, self, n);
      } else {
        if (method == "clear" && self)
          emptyContainer(s, self);
        result = fresh(method, n->type);
      }
      out.push_back({std::move(s), result});
    }
  }
  cap(out);
  return out;
}

/// Containers a range-`for` walks: their elements may be written through the
/// loop variable.
void Engine::noteLoose(const ir::Node& n) {
  if (n.kind == K::ForRange && n.kids.size() >= 2) {
    const ir::Node* range = strip(n.kids[n.kids.size() - 2]);
    if (range && range->kind == K::DeclRef)
      loose_.insert(range->declId);
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      noteLoose(*k);
  }
}

/// `std::vector<T> v;` and `v.begin()` written on their own.
void Engine::declareContainer(State& st, const ir::Node* var, RegionId region) {
  if (!isContainerType(var->type) || loose_.count(var->declId))
    return;
  const ir::Node* init = var->kids.empty() ? nullptr : strip(var->kids.back());
  if (!init || (init->kind == K::Call && init->kids.empty()))
    emptyContainer(st, region);
}

} // namespace kagami::engine
