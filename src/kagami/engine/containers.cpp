// src/kagami/engine/containers.cpp — values kept in a standard container
// (T-100).
//
// A container is not followed element by element. While everything put into it
// is known to be one and the same value, any element read from it is that
// value: `v.push_back(p); ... v[i]`. Two
// different values, or anything that may change an element some other way (an
// iterator, a method not listed here, code that is not looked into) makes its
// elements unknown. Two places inside the container's region hold this: the
// value, and the mark that nothing else is in it. A map has one such value for
// each constant key, since reading a key it does not have makes a new element.

#include "engine/engine_impl.h"

#include <set>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

constexpr midend::IntType kMark{32, true, false};

// Keys of Field regions that no declaration has.
constexpr int kElement = -7, kComplete = -8, kSomeKey = -9;
/// The elements of a map: kFirstKey - key, for keys below kKeys.
constexpr int kFirstKey = -1'000'000, kKeys = 1'000'000;
/// What the place kComplete holds.
constexpr int kEmpty = 1, kFilled = 2;

/// The unqualified name of the standard class `type` is, or "".
std::string standardClass(const ir::Type* type) {
  if (isReferenceType(type))
    type = type->pointee;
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
  return r.kind == RegionKind::Field &&
         (r.key == kElement || r.key == kSomeKey || r.key <= kFirstKey);
}

void Engine::emptyContainer(State& st, RegionId container) {
  st.store.eraseIf([&](const auto& item) { return u_.within(item.first, container); });
  st.store[u_.region(RegionKind::Field, container, kComplete)] = Value::integer(kEmpty, kMark);
}

void Engine::spoilContainer(State& st, RegionId container) {
  st.store.eraseIf([&](const auto& item) { return u_.within(item.first, container); });
}

/// Writes `v` to an element: to the one of a known key of a map, or to some
/// element of a sequence.
void Engine::putElement(State& st, RegionId place, const Value& v) {
  const Region r = u_.get(place);
  const RegionId container = r.parent;
  escape(st, v); // the container keeps it
  const RegionId mark = u_.region(RegionKind::Field, container, kComplete);
  const Value* state = st.store.find(mark);
  if (!state)
    return;
  if (r.key == kSomeKey) {
    spoilContainer(st, container);
    return;
  }
  const bool empty = state->bits == kEmpty;
  const Value* was = st.store.find(place);
  const bool followed = v.kind != Value::Kind::Aggregate && v.kind != Value::Kind::Uninit;
  if (r.key <= kFirstKey) {
    if (followed)
      st.store[place] = v;
    else
      st.store.erase(place);
    return;
  }
  // Without a value in a container that is not empty, it was changed by
  // something that is not followed.
  const bool same = was ? was->kind == v.kind && was->id == v.id && was->bits == v.bits : empty;
  if (!followed || !same) {
    spoilContainer(st, container);
    return;
  }
  st.store[place] = v;
  st.store[mark] = Value::integer(kFilled, kMark);
}

Value Engine::element(State& st, RegionId place, const ir::Node* read) {
  const RegionId container = place ? u_.get(place).parent : 0;
  const Value* v = container && st.store.find(u_.region(RegionKind::Field, container, kComplete))
                       ? st.store.find(place)
                       : nullptr;
  return v ? *v : fresh(exprText(read), read->type);
}

/// The place of `c[i]`, `c.at(i)` or `c.front()` (no index). A key that a map
/// may not have gives a new element, so the one of a map is known by its key.
Place Engine::elementOf(RegionId container, const ir::Type* type, const Value* index,
                        const ir::Node* n) {
  Place element;
  element.type = n->type;
  element.name = exprText(n);
  const std::string name = standardClass(type);
  if (!container)
    return element;
  if (name != "map" && name != "unordered_map")
    element.region = u_.region(RegionKind::Field, container, kElement);
  else if (!index)
    return element;
  else if (index->kind == Value::Kind::Int && index->bits >= 0 && index->bits < kKeys)
    element.region =
        u_.region(RegionKind::Field, container, kFirstKey - static_cast<int>(index->bits));
  else
    element.region = u_.region(RegionKind::Field, container, kSomeKey);
  return element;
}

Places Engine::elementPlace(State st, const ir::Node* n, const ir::Node* container,
                            const ir::Node* index) {
  Places out;
  for (Out& i : eval(std::move(st), index)) {
    for (PlaceOut& p : place(std::move(i.state), container, true))
      out.push_back(
          {std::move(p.state), elementOf(p.place.region, typeOf(container), &i.value, n)});
  }
  cap(out);
  return out;
}

/// The places a method call returns a reference to, if it is one of those that
/// return an element of a container.
std::optional<Places> Engine::elementReturned(State& st, const ir::Node* n) {
  const ir::Node* callee = n->kids.empty() ? nullptr : strip(n->kids.front());
  if (!callee || callee->kind != K::MemberRef || callee->kids.empty() || !callee->name.empty())
    return std::nullopt;
  const ir::Node* base = callee->kids.front();
  const ir::Type* type = typeOf(base);
  const bool pointer = isPointerType(type);
  if (pointer)
    type = type->pointee;
  const std::string& method = callee->method;
  const bool one = method == "front" || method == "back" || method == "top";
  if (!isContainerType(type) ||
      !(one ? n->kids.size() == 1 : method == "at" && n->kids.size() == 2))
    return std::nullopt;
  Outs indexes;
  if (one)
    indexes.push_back({std::move(st), Value{}});
  else
    indexes = eval(std::move(st), n->kids[1]);
  Places out;
  for (Out& i : indexes) {
    const Value* index = one ? nullptr : &i.value;
    if (!pointer) {
      for (PlaceOut& p : place(std::move(i.state), base, true))
        out.push_back({std::move(p.state), elementOf(p.place.region, type, index, n)});
      continue;
    }
    for (Out& o : eval(std::move(i.state), base)) {
      if (deref(o.state, o.value, callee, base))
        out.push_back({std::move(o.state), elementOf(targetOf(o.value), type, index, n)});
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
      (args == 2 && method == "insert" && position(n->kids[1])) ||
      // With a count; otherwise the two are a range of other values.
      (args == 3 && method == "insert" && position(n->kids[1]) &&
       midend::intTypeOf(typeOf(n->kids[2])).has_value()) ||
      (args == 2 && method == "assign" && midend::intTypeOf(typeOf(n->kids[1])).has_value());
  const bool looks = method == "size" || method == "empty" || method == "capacity" ||
                     method == "max_size" || method == "length" || method == "count" ||
                     method == "reserve" || method == "shrink_to_fit" || method == "clear";

  if (auto elements = elementReturned(st, n)) {
    Outs out;
    for (PlaceOut& p : *elements) {
      emit(p.state, &Hooks::onCall, CallEvent{n, "." + method, {}});
      const Value v = element(p.state, p.place.region, n);
      out.push_back({std::move(p.state), v});
    }
    return out;
  }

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
  if (!adds && !looks) {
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
        const RegionId mark = self ? u_.region(RegionKind::Field, self, kComplete) : 0;
        if (method == "assign" && mark && s.store.find(mark))
          emptyContainer(s, self);
        if (self)
          putElement(s, u_.region(RegionKind::Field, self, kElement), p.value);
        result = fresh(method, n->type);
      } else {
        if (method == "clear" && self &&
            s.store.find(u_.region(RegionKind::Field, self, kComplete)))
          emptyContainer(s, self);
        result = fresh(method, n->type);
      }
      out.push_back({std::move(s), result});
    }
  }
  cap(out);
  return out;
}

/// A range-`for` may write the elements of what it walks.
void Engine::walkContainer(State& st, const ir::Node* range) {
  const ir::Node* named = strip(range);
  if (!isContainerType(typeOf(named)))
    return;
  const Places walked = place(st, named, true);
  if (const RegionId container = walked.size() == 1 ? walked.front().place.region : 0) {
    spoilContainer(st, container);
    return;
  }
  // Which one is unknown: it may be any.
  st.store.eraseIf([&](const auto& item) {
    const Region r = u_.get(item.first);
    return r.kind == RegionKind::Field && r.key == kComplete;
  });
}

/// `std::vector<T> v;` and `v.begin()` written on their own.
void Engine::declareContainer(State& st, const ir::Node* var, RegionId region) {
  if (!isContainerType(var->type))
    return;
  const ir::Node* init = var->kids.empty() ? nullptr : strip(var->kids.back());
  if (!init || (init->kind == K::Call && init->kids.empty()))
    emptyContainer(st, region);
}

} // namespace kagami::engine
