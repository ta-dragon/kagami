// src/kagami/engine/call.cpp — calls explored from their call sites (T-88).
//
// A call of a function whose body is known is explored on the caller's state
// with the hooks active, so that a value made in one function and misused in
// another is seen. What a callee finds out by testing a value the caller
// passed or keeps only prunes paths afterwards (Facts::assumed): a defensive
// check says nothing about the caller. A call that cannot be explored
// completely (depth, recursion, size, budget) is treated as unknown code.

#include "engine/engine_impl.h"

#include <unordered_set>

namespace kagami::engine {

using K = ir::Node::Kind;
using midend::IntType;

namespace {

/// How far beyond Limits::depth small functions are followed.
constexpr int kWrapperDepth = 6;

std::string literalText(const Value& v) {
  if (v.kind == Value::Kind::Null)
    return "null";
  return v.kind == Value::Kind::Int ? std::to_string(v.bits) : std::string();
}

/// The entry facts of a symbol, or none.
Facts entryFacts(const Frame& f, SymId s) {
  const Facts* before = f.entryFacts.find(s);
  return before ? *before : Facts{};
}

/// The state as far as what happens next depends on it, the checks of tainted
/// data aside.
State withoutChecks(State st) {
  std::vector<SymId> syms;
  for (const auto& [s, t] : st.taint.values)
    syms.push_back(s);
  for (const SymId s : syms)
    st.taint.values[s].flags &= static_cast<std::uint16_t>(~Taint::kChecks);
  std::vector<RegionId> regions;
  for (const auto& [r, t] : st.taint.text)
    regions.push_back(r);
  for (const RegionId r : regions)
    st.taint.text[r].flags &= static_cast<std::uint16_t>(~Taint::kChecks);
  return st;
}

/// Two ways to return the same: checked is what was checked on both.
void keepCommonChecks(State& st, const State& other) {
  const auto common = [](Taint& t, const Taint* o) {
    const std::uint16_t checks = o ? t.flags & o->flags & Taint::kChecks : 0;
    t.flags = static_cast<std::uint16_t>((t.flags & ~Taint::kChecks) | checks);
  };
  std::vector<SymId> syms;
  for (const auto& [s, t] : st.taint.values)
    syms.push_back(s);
  for (const SymId s : syms)
    common(st.taint.values[s], other.taint.values.find(s));
  std::vector<RegionId> regions;
  for (const auto& [r, t] : st.taint.text)
    regions.push_back(r);
  for (const RegionId r : regions)
    common(st.taint.text[r], other.taint.text.find(r));
}

} // namespace

void Engine::forgetCharacters(State& st) const {
  // A character read from a text is read again from it: what it was is not
  // needed. (Not one which a write put where nothing had been written.)
  st.store.eraseIf([&](const auto& item) {
    const Taint* t = item.second.isSym() ? st.taint.values.find(item.second.id) : nullptr;
    return t && t->has(Taint::kCharacter) && regionTaint(st, item.first) != nullptr &&
           !unwritten(st, item.first);
  });
  std::vector<SymId> read;
  for (const auto& [s, t] : st.taint.values) {
    if (t.has(Taint::kCharacter))
      read.push_back(s);
  }
  for (const SymId s : read) {
    st.facts.erase(s);
    // A character still in a variable is met again.
    bool held = false;
    for (const auto& [region, value] : st.store)
      held = held || (value.isSym() && value.id == s);
    if (!held)
      st.taint.values.erase(s);
  }
  // An element's note of its own says what was shown of that character.
  st.taint.text.eraseIf([&](const auto& item) {
    if (!item.first || u_.get(item.first).kind != RegionKind::Element)
      return false;
    const Taint* whole = regionTaint(st, u_.get(item.first).parent);
    return whole != nullptr;
  });
}

const ir::Node* Engine::bodyOf(int declId, const std::string& name) const {
  if (options_.program)
    return declId >= 0 ? options_.program->body(declId) : nullptr;
  if (options_.inlineCallees) { // the executor's table, by name
    const auto it = options_.inlineCallees->find(name);
    if (it != options_.inlineCallees->end())
      return it->second;
  }
  return nullptr;
}

bool Engine::boundArray(int declId) const {
  if (!inCallee())
    return false;
  const auto it = decls_.find(declId);
  return it != decls_.end() && it->second->kind == K::ParmVar && isArrayType(it->second->type);
}

/// The value of a global that nothing changes.
Value Engine::constantValue(const State& st, const ir::Node& var) {
  const ir::Node* init = var.kids.empty() ? nullptr : var.kids.back();
  if (!init) { // static storage starts as zero
    if (isPointerType(var.type))
      return Value::null();
    const auto t = midend::intTypeOf(var.type);
    return t ? Value::integer(0, *t) : fresh(var.name, var.type);
  }
  const bool wasQuiet = quiet_;
  quiet_ = true;
  State scratch = st;
  Outs values = eval(std::move(scratch), init);
  quiet_ = wasQuiet;
  if (values.empty())
    return fresh(var.name, var.type);
  State& after = values.front().state;
  Value v = values.front().value;
  if (isPointerType(var.type) && ir::isNullConstant(init))
    v = Value::null();
  return convert(after, v, var.type);
}

std::optional<Outs> Engine::exploreCall(const State& st, const ir::Node* call, const ir::Node& fn,
                                        const std::vector<Value>& args,
                                        const std::vector<Place>& refs, RegionId self) {
  Frame& caller = *frame_;
  const bool limited = options_.program != nullptr;
  if (caller.depth >= (limited ? options_.limits.depth + kWrapperDepth : 1) || gaveUp_.count(&fn) ||
      stopped_)
    return std::nullopt;
  for (const Frame* f = &caller; f; f = f->parent) {
    if (f->fn == &fn)
      return std::nullopt; // recursion
  }
  const midend::Cfg* cfg = nullptr;
  if (options_.program) {
    cfg = options_.program->cfg(fn);
  } else {
    std::unique_ptr<midend::Cfg>& slot = cfgs_[&fn];
    if (!slot)
      slot = midend::buildCfg(const_cast<ir::Node*>(&fn));
    cfg = slot.get();
  }
  if (!cfg || cfg->blocks.empty() || (limited && cfg->blocks.size() > options_.limits.calleeBlocks))
    return std::nullopt;
  // Wrappers of wrappers are followed deeper, and after the steps have run out.
  const bool small = limited && WrapperFacts::small(fn, *cfg);
  if (limited && !small && caller.depth >= options_.limits.depth)
    return std::nullopt;
  const size_t total = options_.limits.inlineSteps * (small ? 2 : 1);
  if (limited && (inlineSteps_ >= total || options_.program->costly(fn)))
    return std::nullopt;
  // Whether this call has all the steps one may take; with fewer, running out
  // of them says nothing about the callee.
  const bool whole = caller.depth == 0 && total - inlineSteps_ >= options_.limits.calleeSteps;
  collectDeclarations(fn);

  Frame f;
  f.cfg = cfg;
  f.fn = &fn;
  f.shape = &shapeOf(*cfg);
  f.parent = &caller;
  f.before = &st;
  f.depth = caller.depth + 1;
  f.self = self ? self : u_.region(RegionKind::This, 0, 0);
  f.own = &own_[&fn];
  f.call = call;
  const size_t fair = std::min(total, inlineSteps_ + options_.limits.calleeSteps);
  f.stepLimit = caller.depth == 0 ? fair
                : small           ? std::max(fair, caller.stepLimit)
                                  : caller.stepLimit;

  State in = st;
  f.symsBefore = u_.symCount();
  for (const auto& [region, object] : in.objects) {
    if (u_.get(region).kind == RegionKind::Heap && object.status == Object::Status::Allocated)
      f.heapBefore.insert(region);
  }
  PathEvent entry;
  entry.kind = PathEvent::Kind::Call;
  entry.node = call;
  entry.stmt = &fn;
  entry.text = fn.name;
  record(in, std::move(entry));

  // The parameters. Arguments follow the callee expression, if there is one.
  const size_t first = call->kids.size() >= args.size() ? call->kids.size() - args.size() : 0;
  size_t i = 0;
  for (const ir::Node* k : fn.kids) {
    if (!k || k->kind != K::ParmVar || k->declId < 0)
      continue;
    const RegionId region = u_.region(RegionKind::Local, 0, k->declId);
    havoc(in, region);
    in.objects.erase(region);
    if (i >= args.size()) {
      ++i;
      continue;
    }
    const ir::Node* expr = first + i < call->kids.size() ? call->kids[first + i] : nullptr;
    Value v = args[i];
    if (isReferenceType(k->type)) {
      RegionId target = i < refs.size() ? refs[i].region : 0;
      if (!target) { // bound to a temporary
        target = u_.region(RegionKind::Local, region, -16 - call->id);
        havoc(in, target);
        in.store[target] = v;
      }
      v = Value::address(target);
    } else if (isPointerType(k->type) && expr && ir::isNullConstant(expr)) {
      v = Value::null();
    }
    store(in, Place{region, k->type, k->declId, k->name, {k->declId}}, v);
    PathEvent bind;
    bind.node = expr ? expr : call;
    bind.target = k->declId;
    declRefs(expr, bind.sources);
    bind.text = literalText(v);
    if (v.isSym() && u_.sym(v.id).region && u_.rootKind(u_.sym(v.id).region) == RegionKind::Heap)
      bind.region = u_.rootOf(u_.sym(v.id).region);
    record(in, std::move(bind));
    ++i;
  }
  for (; i < args.size(); ++i)
    escape(in, args[i]); // variadic: what va_arg reads is unknown
  declareSkippable(in, fn);

  f.entryFacts = in.facts;
  f.entryRelations = in.relations.size();
  f.entrySplits = in.splits;
  f.loops = std::move(in.loops);
  in.loops.clear();

  frame_ = &f;
  std::vector<State> states;
  states.push_back(std::move(in));
  // A constructor's member initializers run before its body and are not in
  // the CFG.
  for (const ir::Node* k : fn.kids) {
    if (!k || k->kind != K::MemberInit || k->declId < 0 || k->kids.size() != 1)
      continue;
    const ir::Node* init = k->kids.front();
    const RegionId field = u_.region(RegionKind::Field, f.self, k->declId);
    std::vector<State> next;
    for (State& s : states) {
      for (Out& o : eval(std::move(s), init)) {
        if (o.value.kind == Value::Kind::Aggregate || isRecordType(typeOf(init))) {
          escape(o.state, o.value);
          havoc(o.state, field);
        } else {
          assign(o.state, Place{field, typeOf(init), -1, k->name, {}}, o.value, k, init, false);
        }
        next.push_back(std::move(o.state));
      }
    }
    states = std::move(next);
  }
  explore(f, std::move(states));
  frame_ = &caller;

  if (f.failed) {
    // What was explored beyond the failure is extra: the calls after this one
    // are left the steps they had when it was given up there.
    inlineSteps_ = std::min(inlineSteps_, f.failedAt);
    if (limited && (!f.failedBySteps || whole))
      options_.program->noteCostly(fn);
    if (caller.depth == 0)
      gaveUp_.insert(&fn); // do not spend the budget on it again
    return std::nullopt;
  }
  if (f.returns.size() > options_.limits.calleeReturns && limited) {
    options_.program->noteCostly(fn);
    return std::nullopt;
  }
  result_.contextual = true; // a call that was given up changes nothing
  const unsigned splits = f.entrySplits + (f.returns.size() > 1);
  for (Out& o : f.returns)
    o.state.splits = splits;
  return std::move(f.returns);
}

/// A null this call put into memory of the caller's: still null, and known to
/// be a callee's doing.
void Engine::markStoredNulls(State& st) {
  std::vector<RegionId> nulls;
  for (const auto& [region, v] : st.store) {
    if (v.kind != Value::Kind::Null)
      continue;
    const Value* was = frame_->before->store.find(region);
    if (!was || was->kind != Value::Kind::Null)
      nulls.push_back(region);
  }
  for (const RegionId region : nulls) {
    SymInfo info;
    info.op = frame_->fn->name;
    info.pointer = true;
    info.stored = true;
    const SymId s = u_.newSym(std::move(info));
    u_.sym(s).origin = s;
    st.facts[s].nullness = Nullness::Null;
    const std::uint8_t flags = st.store[region].flags;
    st.store[region] = Value::sym(s);
    st.store[region].flags = flags;
  }
}

void Engine::settleObjects(State& st, const Value& value, const ir::Node* at) {
  const Frame& f = *frame_;
  // What the caller can still reach: from the returned value and from memory
  // that is not the callee's own.
  std::unordered_map<RegionId, std::vector<const Value*>> inside;
  std::vector<const Value*> todo{&value};
  for (const auto& [region, v] : st.store) {
    const Region& root = u_.get(u_.rootOf(region));
    if (root.kind == RegionKind::Heap || (root.kind == RegionKind::Local && f.own->count(root.key)))
      inside[u_.rootOf(region)].push_back(&v);
    else
      todo.push_back(&v);
  }
  std::unordered_set<RegionId> reached;
  std::unordered_set<SymId> seen;
  const std::function<void(RegionId)> mark = [&](RegionId r) {
    if (!r || !reached.insert(u_.rootOf(r)).second)
      return;
    const auto it = inside.find(u_.rootOf(r));
    if (it != inside.end())
      todo.insert(todo.end(), it->second.begin(), it->second.end());
  };
  while (!todo.empty()) {
    const Value v = *todo.back();
    todo.pop_back();
    if (v.kind == Value::Kind::Addr || v.kind == Value::Kind::Aggregate) {
      mark(v.id);
    } else if (v.isSym() && seen.insert(v.id).second) {
      mark(u_.sym(v.id).region);
      for (const Value& a : u_.sym(v.id).args)
        todo.push_back(&a);
    }
  }
  std::vector<RegionId> made;
  for (const auto& [region, object] : st.objects) {
    if (u_.get(region).kind == RegionKind::Heap && object.status == Object::Status::Allocated &&
        !object.escaped && !f.heapBefore.count(region))
      made.push_back(region);
  }
  for (const RegionId region : made) {
    Object& object = st.objects[region];
    if (object.family == Family::Stack) {
      object.dead = true; // alloca: gone with the callee, never to be released
    } else if (reached.count(region)) {
      object.allocNode = f.call; // the caller's to release now
    } else {
      emit(st, &Hooks::onLeak, LeakEvent{region, object, ExitKind::Return, at});
      st.objects[region].escaped = true; // reported
    }
  }
}

std::optional<Facts> Engine::heard(const State& st, const Value& v) const {
  if (!inCallee() || !v.isSym())
    return std::nullopt;
  const Frame& f = *frame_;
  if (v.id >= f.symsBefore && !inputs_.count(v.id))
    return std::nullopt; // the callee's own value
  const Facts* now = st.facts.find(v.id);
  if (!now)
    return std::nullopt;
  const Facts was = entryFacts(f, v.id);
  const bool narrowed = now->range && (!was.range || !(*was.range == *now->range));
  if (!narrowed && !(now->nullness == Nullness::Null && was.nullness != Nullness::Null))
    return std::nullopt;
  return was;
}

/// The null `ret` gives is the answer to what `call` asked (a precondition of
/// `fn`), not a failure the caller has to expect.
bool Engine::answersCall(const ir::Node& fn, const ir::Node* ret, const ir::Node* call) {
  if (!ret || ret->kind != K::Return || !call || call->kind != K::Call)
    return false;
  const std::set<size_t>* params = options_.program->wrappers().precondition(fn, ret);
  if (!params)
    return false;
  // With a constant for an argument the condition is decided by the caller.
  return std::none_of(params->begin(), params->end(), [&](size_t i) {
    const ir::Node* arg = i + 1 < call->kids.size() ? call->kids[i + 1] : nullptr;
    const ir::Node* s = strip(arg);
    return arg && (ir::isNullConstant(arg) || (s && s->kind == K::IntegerLiteral));
  });
}

void Engine::leaveCallee(State st, Value value, const ir::Node* at) {
  Frame& f = *frame_;
  const ir::Type* type = f.fn->type ? f.fn->type->returnType : nullptr;

  // A returned null is an unchecked result for the caller, unless it tests it.
  // A null the caller's own data held stays that value: other things are known
  // of it.
  const bool callers = value.isSym() && (value.id < f.symsBefore || inputs_.count(value.id) != 0);
  if (options_.program && isPointerType(type) && !callers &&
      nullness(st, value) == Nullness::Null) {
    // `return lookup(x);` passes on what the inner call answered.
    const SymId inner = value.isSym() ? u_.sym(value.id).origin : 0;
    SymInfo info;
    info.op = f.fn->name;
    info.pointer = true;
    info.source = f.call;
    info.answered = (inner && u_.sym(inner).answered) || answersCall(*f.fn, at, f.call);
    info.mayBeNull = !info.answered;
    const SymId s = u_.newSym(std::move(info));
    u_.sym(s).origin = s;
    value = Value::sym(s);
    // On this path it is null, so the caller's tests of it go one way; to the
    // checkers it is what a callee found: a result nobody has tested.
    Facts& facts = st.facts[s];
    facts.nullness = Nullness::Null;
    facts.assumed = true;
  }
  if (value.kind == Value::Kind::Aggregate) {
    const Region& root = u_.get(u_.rootOf(value.id));
    if (root.kind == RegionKind::Local && f.own->count(root.key)) {
      const RegionId copy = u_.region(RegionKind::Local, 0, -16 - f.call->id);
      havoc(st, copy);
      store(st, Place{copy, type}, value);
      value.id = copy;
    }
  }
  const auto owned = [&](RegionId r) {
    const Region& root = u_.get(u_.rootOf(r));
    return root.kind == RegionKind::Local && f.own->count(root.key) != 0;
  };
  // A block the callee allocated and then lost to a failed reallocation is the
  // callee's to answer for, before it is taken for a plain leak.
  if (options_.program && !st.lost.empty()) {
    State view = st;
    view.store.eraseIf([&](const auto& item) { return owned(item.first); });
    view.store[u_.region(RegionKind::Global, 0, -16 - f.depth)] = value;
    view.reallocs = {};
    std::erase_if(view.lost, [&](const auto& l) {
      return u_.rootKind(l.second) != RegionKind::Heap || f.heapBefore.count(l.second) != 0;
    });
    for (const RegionId old : lostByRealloc(view, ExitKind::Return, at)) {
      st.objects[old].escaped = true; // reported
      std::erase_if(st.lost, [&](const auto& l) { return l.second == old; });
    }
  }
  if (options_.program)
    settleObjects(st, value, at);
  if (f.failed)
    return; // the result of the call is not used

  // The callee's variables end here; whoever still points at one can be told.
  std::vector<RegionId> referred;
  const auto refer = [&](const Value& v) {
    const RegionId to = v.kind == Value::Kind::Addr ? v.id : v.isSym() ? u_.sym(v.id).region : 0;
    if (to && owned(to))
      referred.push_back(u_.rootOf(to));
  };
  refer(value);
  for (const auto& [region, v] : st.store) {
    if (!owned(region))
      refer(v);
  }
  st.store.eraseIf([&](const auto& item) { return owned(item.first); });
  markStoredNulls(st);
  st.objects.eraseIf([&](const auto& item) { return owned(item.first); });
  st.strings.eraseIf([&](const auto& item) { return owned(item.first); });
  st.taint.text.eraseIf([&](const auto& item) { return item.first && owned(item.first); });
  for (const RegionId r : referred)
    st.objects[r].dead = true;
  std::erase_if(st.uninit, owned);
  std::erase_if(st.fresh, [&](int d) { return f.own->count(d) != 0; });

  // What the callee found out about the caller's values by testing them.
  std::vector<SymId> learned;
  for (const auto& [s, facts] : st.facts) {
    const auto input = inputs_.find(s);
    if (s >= f.symsBefore && (input == inputs_.end() || input->second < f.depth))
      continue;
    const Facts before = entryFacts(f, s);
    const bool narrowed = facts.range && (!before.range || !(*before.range == *facts.range));
    if (facts.nullness != before.nullness || narrowed || facts.excluded != before.excluded)
      learned.push_back(s);
  }
  for (const SymId s : learned) {
    const Facts before = entryFacts(f, s);
    Facts& facts = st.facts[s];
    const bool null = facts.nullness == Nullness::Null && before.nullness != Nullness::Null;
    const bool narrowed = facts.range && (!before.range || !(*before.range == *facts.range));
    if ((null || narrowed) && !facts.assumed) {
      facts.assumed = true;
      facts.seen = before.assumed ? before.seen : before.range;
    }
    facts.zeroAdmitted = before.zeroAdmitted;
  }

  PathEvent back;
  back.kind = PathEvent::Kind::Return;
  back.node = at;
  back.stmt = f.call;
  if (at->kind == K::Return && !at->kids.empty())
    declRefs(at->kids.front(), back.sources);
  record(st, std::move(back));

  st.loops = f.loops;
  st.splits = f.entrySplits;
  const RegionId slot = u_.region(RegionKind::Global, 0, -16 - f.depth);
  st.store[slot] = value;
  collect(st, nullptr, nullptr); // drop what only the callee's variables knew

  // States that differ only in what was found out by testing are one state
  // for the caller, and it knows what it knew before.
  State plain = st;
  for (const SymId s : learned) {
    if (!plain.facts.find(s))
      continue;
    if (const Facts* before = f.entryFacts.find(s))
      plain.facts[s] = *before;
    else
      plain.facts.erase(s);
  }
  if (plain.relations.size() > f.entryRelations)
    plain.relations.resize(f.entryRelations);
  State alike = plain;
  forgetCharacters(alike);
  std::string key = fingerprint(withoutChecks(std::move(alike)));
  st.store.erase(slot);
  plain.store.erase(slot);
  for (size_t i = 0; i < f.returns.size(); ++i) {
    if (f.returnKeys[i] != key)
      continue;
    keepCommonChecks(plain, f.returns[i].state);
    forgetCharacters(plain);
    f.returns[i] = {std::move(plain), value};
    return;
  }
  f.returns.push_back({std::move(st), value});
  f.returnKeys.push_back(std::move(key));
  if (f.returns.size() > options_.limits.forks)
    truncate();
  else if (options_.program && f.returns.size() > options_.limits.calleeReturns)
    truncate(); // the call will be given up
}

} // namespace kagami::engine
