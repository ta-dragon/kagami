// src/kagami/engine/eval.cpp — statements, expressions and conditions in C
// evaluation order; &&, || and ?: fork the path where they branch.

#include "engine/buffers.h"
#include "engine/engine_impl.h"
#include "engine/external_models.h"
#include "engine/wrappers.h"

#include <cmath>
#include <iterator>

namespace kagami::engine {

using K = ir::Node::Kind;
using midend::IntType;

namespace {

constexpr IntType kInt{32, true, false};

/// `sqrt` of a literal, rounded towards zero, as the conversion of
/// `(long)sqrt((double)INT_MAX)` gives it. Of a double it is no integer.
std::optional<long long> rootOfConstant(const ir::Node* n) {
  const auto bare = [](const ir::Node* e) {
    e = strip(e);
    while (e && e->kind == ir::Node::Kind::Cast && !e->kids.empty())
      e = strip(e->kids.back());
    return e;
  };
  n = strip(n);
  if (!n || n->kind != ir::Node::Kind::Call || n->kids.size() != 2)
    return std::nullopt;
  const ir::Node* callee = strip(n->kids.front());
  const ir::Node* of = bare(n->kids.back());
  if (!callee || (callee->name != "sqrt" && callee->name != "sqrtl") || !of ||
      of->kind != ir::Node::Kind::IntegerLiteral || !of->intValue || *of->intValue < 0)
    return std::nullopt;
  const long long x = static_cast<long long>(*of->intValue);
  long long r = static_cast<long long>(std::sqrt(static_cast<long double>(x)));
  while (r > 0 && r > x / r)
    --r;
  while (r + 1 <= x / (r + 1))
    ++r;
  return r;
}
constexpr int kPointerOfUnion = -3;

template <class T> void append(std::vector<T>& to, std::vector<T>&& from) {
  to.insert(to.end(), std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
}

bool isControl(const ir::Node& n) {
  switch (n.kind) {
  case K::Compound:
  case K::If:
  case K::While:
  case K::DoWhile:
  case K::For:
  case K::ForRange:
  case K::Switch:
  case K::Try:
    return true;
  default:
    return std::any_of(n.kids.begin(), n.kids.end(),
                       [](const ir::Node* k) { return k && isControl(*k); });
  }
}

/// `T&` or `T*` whose target the callee must not write.
bool isConstTarget(const ir::Type* t) {
  if (!t || t->canonicalKind != ir::Type::Kind::Pointer)
    return false;
  const std::string& s = t->spelling;
  const size_t mark = s.find_last_of("*&");
  return mark != std::string::npos && s.rfind("const ", 0) == 0 && s.find_first_of("*&") == mark;
}

/// The operator function an overloaded operator expression calls, if it is one.
const ir::Node* operatorOf(const ir::Node& call) {
  for (const ir::Node* k : call.kids) {
    const ir::Node* s = strip(k);
    // "operator new" and conversions have a space after the keyword.
    if (s && s->kind == K::DeclRef && s->name.size() > 8 && s->name.rfind("operator", 0) == 0 &&
        std::string("+-*/%^&|~!=<>,([").find(s->name[8]) != std::string::npos)
      return s;
  }
  return nullptr;
}

/// The container and the index of `c[i]` on a standard container, or nulls.
std::pair<const ir::Node*, const ir::Node*> subscriptOf(const ir::Node& call) {
  const ir::Node* op = operatorOf(call);
  if (!op || op->name != "operator[]")
    return {};
  std::vector<const ir::Node*> operands;
  for (const ir::Node* k : call.kids) {
    if (k && strip(k) != op)
      operands.push_back(k);
  }
  if (operands.size() != 2 || !isContainerType(typeOf(operands[0])))
    return {};
  return {operands[0], operands[1]};
}

const ir::Type* functionType(const ir::Node* callee) {
  const ir::Type* t = callee ? callee->type : nullptr;
  for (int hop = 0; t && t->kind != ir::Type::Kind::Function && hop < 8; ++hop)
    t = t->pointee ? t->pointee : t->base;
  return t && t->kind == ir::Type::Kind::Function ? t : nullptr;
}

std::optional<long long> charValue(const std::string& spelling) {
  const size_t quote = spelling.find('\''); // after L, u, U or u8
  const std::string text = quote <= 2 ? spelling.substr(quote) : std::string();
  if (text == "'\\0'")
    return 0;
  if (text.size() == 3 && text.front() == '\'' && text.back() == '\'')
    return static_cast<unsigned char>(text[1]);
  return std::nullopt;
}

/// `v`, computed by `expr`, used as a pointer: a null pointer constant is
/// null however it was spelled (a macro literal has no literalValue()).
Value asPointer(Value v, const ir::Node* expr) {
  return expr && ir::isNullConstant(expr) ? Value::null() : v;
}

std::string valueText(const Value& v) {
  if (v.kind == Value::Kind::Null)
    return "null";
  if (v.kind == Value::Kind::Int)
    return std::to_string(v.bits);
  return {};
}

} // namespace

bool isFunctionName(const ir::Node* callee) {
  if (!callee || callee->kind != K::DeclRef || !callee->type)
    return false;
  return callee->type->canonicalKind == ir::Type::Kind::Function ||
         (callee->name.starts_with("__builtin_") &&
          (findModel(callee->name) || findTransfer(callee->name) ||
           findExternalModel(callee->name, nullptr)));
}

void Engine::cap(Outs& outs) {
  if (outs.size() > options_.limits.forks) {
    outs.resize(options_.limits.forks);
    truncate();
  }
}
void Engine::cap(Conds& outs) {
  if (outs.size() > options_.limits.forks) {
    outs.resize(options_.limits.forks);
    truncate();
  }
}
void Engine::cap(Places& outs) {
  if (outs.size() > options_.limits.forks) {
    outs.resize(options_.limits.forks);
    truncate();
  }
}

Outs Engine::evalAll(State st, const std::vector<ir::Node*>& kids) {
  Outs outs;
  outs.push_back({std::move(st), Value{}});
  for (const ir::Node* k : kids) {
    if (!k)
      continue;
    Outs next;
    for (Out& o : outs)
      append(next, eval(std::move(o.state), k));
    outs = std::move(next);
    cap(outs);
  }
  return outs;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

std::vector<State> Engine::exec(Frame& f, State st, const ir::Node* s) {
  std::vector<State> out;
  if (!s)
    return {std::move(st)};
  if (walked_.count(s))
    walkContainer(st, s);
  switch (s->kind) {
  case K::DeclStmt: {
    out.push_back(std::move(st));
    for (const ir::Node* k : s->kids) {
      std::vector<State> next;
      for (State& x : out)
        append(next, exec(f, std::move(x), k));
      out = std::move(next);
    }
    return out;
  }
  case K::Var:
    declare(std::move(st), s, out);
    if (s->isImplicit) {
      for (State& x : out)
        taintElement(x, s);
    }
    return out;
  case K::NullStmt:
  case K::Break:
  case K::Continue:
  case K::Goto:
  case K::Record:
  case K::Enum:
  case K::Typedef:
  case K::Function:
    return {std::move(st)};
  case K::Return: {
    const ir::Node* expr = s->kids.empty() ? nullptr : s->kids.front();
    Outs values;
    if (expr)
      values = eval(std::move(st), expr);
    else
      values.push_back({std::move(st), Value{}});
    const ir::Type* type = f.fn->type ? f.fn->type->returnType : nullptr;
    for (Out& o : values) {
      if (expr) {
        if (isPointerType(type))
          o.value = asPointer(o.value, expr);
        if (midend::intTypeOf(type))
          emit(o.state, &Hooks::onOperator, OperatorEvent{s, o.value, Value{}, type});
        o.value = convert(o.state, o.value, type);
        emit(o.state, &Hooks::onReturn, ReturnEvent{s, o.value});
        if (f.depth == 0)
          escape(o.state, o.value);
      }
      if (options_.keepExitStates && expr && f.depth == 0) {
        const RegionId slot = u_.region(RegionKind::Global, 0, RunResult::kReturnSlot);
        o.state.store[slot] = o.value;
      }
      for (State& left : leaveScope(f, std::move(o.state), s))
        exitPath(std::move(left), ExitKind::Return, s, o.value);
    }
    return {};
  }
  default: {
    Outs values = isControl(*s) && s->kind != K::Lambda ? havocExpression(std::move(st), s)
                                                        : eval(std::move(st), s);
    const ir::Node* expr = strip(s);
    for (Out& o : values) {
      if (expr && expr->kind == K::Throw)
        escape(o.state, o.value);
      out.push_back(std::move(o.state));
    }
    return out;
  }
  }
}

/// Statement expressions and other constructs with control flow inside:
/// nothing they may write is known afterwards.
Outs Engine::havocExpression(State st, const ir::Node* n) {
  widen(st, {n}, nullptr, {});
  Outs out;
  out.push_back({std::move(st), fresh("(opaque)", typeOf(n))});
  return out;
}

namespace {

/// A local of this type holds nothing until written: no constructor runs, and
/// none could for a dependent type.
bool startsUnwritten(const ir::Type* type) {
  const ir::Type* element = type;
  while (isArrayType(element) && element->elementType)
    element = element->elementType;
  if (element && (element->canonicalKind == ir::Type::Kind::Dependent ||
                  element->canonicalKind == ir::Type::Kind::Unresolved ||
                  (isRecordType(element) && !element->isPod)))
    return false;
  return !isReferenceType(type);
}

} // namespace

void Engine::declareSkippable(State& st, const ir::Node& fn) {
  const auto it = skippable_.find(&fn);
  if (it == skippable_.end())
    return;
  for (const ir::Node* var : it->second) {
    if (!startsUnwritten(var->type))
      continue;
    const RegionId region = u_.region(RegionKind::Local, 0, var->declId);
    havoc(st, region);
    if (isRecordType(var->type) || isArrayType(var->type))
      insertSorted(st.uninit, region);
    else
      st.store[region] = Value::uninit();
    PathEvent e;
    e.kind = PathEvent::Kind::Decl;
    e.node = var;
    e.target = var->declId;
    record(st, std::move(e));
  }
}

void Engine::declare(State st, const ir::Node* var, std::vector<State>& out) {
  const int decl = var->declId;
  if (var->hasStaticStorage || decl < 0) {
    out.push_back(std::move(st));
    return;
  }
  const RegionId region = u_.region(RegionKind::Local, 0, decl);
  havoc(st, region);
  st.objects.erase(region);
  st.taint.text.eraseIf([&](const auto& item) { return u_.within(item.first, region); });
  eraseValue(st.fresh, decl);
  const bool aggregate = isRecordType(var->type) || isArrayType(var->type);
  // Not so when a constructor or a dependent type may initialise it.
  const bool plain = startsUnwritten(var->type);
  const ir::Node* init = var->kids.empty() ? nullptr : var->kids.back();
  if (init && isArrayType(var->type)) {
    const ir::Node* s = strip(init);
    if (!s || (s->kind != K::InitList && s->kind != K::StringLiteral))
      init = nullptr; // the size of a variable length array
  }
  // `S s;` in C++ calls a constructor at the variable's name; a trivial one
  // writes nothing.
  if (const ir::Node* s = strip(init);
      s && s->kind == K::Call && s->kids.empty() && s->loc.offset == var->loc.offset && plain)
    init = nullptr;
  if (!init) {
    // `T a[n]`: the only operand is the length.
    const bool vla = isArrayType(var->type) && !var->type->arraySize && var->kids.size() == 1 &&
                     var->type->elementType && var->type->elementType->sizeBytes;
    for (const ir::Node* k : var->kids) {
      if (const ir::Node* s = strip(k); s && s->kind == K::Call && s->kids.empty())
        continue;
      Outs sized = eval(st, k);
      for (Out& o : sized) {
        if (isArrayType(var->type) && intTypeOfValue(o.value))
          emit(o.state, &Hooks::onSize, SizeEvent{var, k, o.value});
      }
      if (sized.empty())
        continue;
      st = std::move(sized.front().state);
      const Value length = sized.front().value;
      if (vla && intTypeOfValue(length)) {
        const long long each = var->type->elementType->sizeBytes;
        st.objects[region].size = {length, Value::integer(each, kInt)};
        u_.setStride(region, each);
      }
    }
    if (plain) {
      if (aggregate)
        insertSorted(st.uninit, region);
      else
        st.store[region] = Value::uninit();
      PathEvent e;
      e.kind = PathEvent::Kind::Decl;
      e.node = var;
      e.target = decl;
      record(st, std::move(e));
    }
    out.push_back(std::move(st));
    return;
  }

  if (isReferenceType(var->type)) {
    for (PlaceOut& p : place(std::move(st), init, true)) {
      if (p.place.region)
        p.state.store[region] = Value::address(p.place.region);
      else if (const RegionId object = madeTemporary(region, init))
        p.state.store[region] = Value::address(object);
      else
        p.state.store[region] = fresh(var->name, nullptr);
      out.push_back(std::move(p.state));
    }
    return;
  }

  const Place target{region, var->type, decl, var->name, {decl}};
  noteExtent(region, var->type);
  // `char a[n] = "..."`, `= {0}`: where the terminator is.
  std::optional<StringFact> text;
  if (const ir::Node* s = strip(init); isArrayType(var->type) && var->type->elementType && s) {
    const ir::Type* element = var->type->elementType;
    if (s->kind == K::StringLiteral) {
      text = literalFact(*s);
    } else if (s->kind == K::InitList && isCharacter(element)) {
      const ir::Node* first = s->kids.empty() ? nullptr : strip(s->kids.front());
      if (!first || (first->kind == K::IntegerLiteral && first->intValue == 0) ||
          (first->kind == K::CharacterLiteral &&
           first->stringValue.find("'\\0'") != std::string::npos))
        text = StringFact{element->sizeBytes, 0, 0};
    }
  }
  for (Out& o : eval(std::move(st), init)) {
    if (aggregate && o.value.kind != Value::Kind::Aggregate) {
      escape(o.state, o.value); // unknown contents, but written
      havoc(o.state, region);
      taintInit(o.state, region, o.value);
    } else {
      assign(o.state, target, o.value, var, init, false);
    }
    declareContainer(o.state, var, region);
    if (text)
      o.state.strings[region] = *text;
    out.push_back(std::move(o.state));
  }
}

void Engine::assign(State& st, const Place& p, Value v, const ir::Node* node, const ir::Node* rhs,
                    bool accumulates) {
  if (!accumulates && isPointerType(p.type))
    v = asPointer(v, rhs);
  if (p.type && midend::intTypeOf(p.type))
    emit(st, &Hooks::onOperator, OperatorEvent{node, v, Value{}, p.type});
  store(st, p, v);
  if (p.region && !u_.get(p.region).weak) {
    if (const Value* stored = st.store.find(p.region))
      v = *stored;
  }
  if (p.decl >= 0) {
    if (v.kind == Value::Kind::Aggregate)
      eraseValue(st.fresh, p.decl);
    else
      insertSorted(st.fresh, p.decl);
  }
  PathEvent e;
  e.node = rhs ? rhs : node;
  e.target = p.decl >= 0 ? p.decl : p.refs.empty() ? -1 : p.refs.front();
  e.accumulates = accumulates || p.decl < 0;
  declRefs(rhs, e.sources);
  e.text = p.decl >= 0 ? valueText(v) : p.name;
  if (v.isSym()) {
    const SymInfo& info = u_.sym(v.id);
    if (info.region && u_.rootKind(info.region) == RegionKind::Heap) {
      e.region = u_.rootOf(info.region);
      const ir::Node* source = strip(rhs);
      while (source && source->kind == K::Cast && !source->kids.empty())
        source = strip(source->kids.back());
      if ((info.op == "alloc" || info.op == "handle") && source &&
          (source->kind == K::Call || source->kind == K::New))
        e.kind = PathEvent::Kind::Alloc;
    }
  }
  record(st, std::move(e));
}

// ---------------------------------------------------------------------------
// Lvalues
// ---------------------------------------------------------------------------

Places Engine::place(State st, const ir::Node* n, bool access) {
  Places out;
  n = strip(n);
  const auto unknown = [&](Outs&& values) {
    for (Out& o : values) {
      Place p;
      p.type = typeOf(n);
      p.name = exprText(n);
      if (o.value.kind == Value::Kind::Aggregate)
        p.region = o.value.id;
      declRefs(n, p.refs);
      out.push_back({std::move(o.state), std::move(p)});
    }
  };
  if (!n) {
    out.push_back({std::move(st), Place{}});
    return out;
  }
  switch (n->kind) {
  case K::DeclRef: {
    Place p;
    p.type = typeOf(n);
    p.name = n->name;
    if (n->declId >= 0) {
      p.decl = n->declId;
      p.refs = {n->declId};
      const bool local = locals_.count(n->declId) != 0;
      p.region = u_.region(local ? RegionKind::Local : RegionKind::Global, 0, n->declId);
      const auto it = decls_.find(n->declId);
      if (it != decls_.end() && isReferenceType(it->second->type)) {
        Value ref;
        if (const Value* v = st.store.find(p.region)) {
          ref = *v;
        } else {
          SymInfo info;
          info.op = n->name;
          info.pointer = true;
          ref = Value::sym(u_.newSym(std::move(info)));
          st.facts[ref.id].nullness = Nullness::NonNull;
          st.store[p.region] = ref;
        }
        p.region = targetOf(ref);
        p.decl = -1;
      }
      if (boundArray(n->declId))
        p.type = nullptr; // read as what it holds, not as an array
    }
    out.push_back({std::move(st), std::move(p)});
    return out;
  }
  case K::MemberRef: {
    Place field;
    field.type = typeOf(n);
    field.name = exprText(n);
    const ir::Node* base = n->kids.empty() ? nullptr : strip(n->kids.front());
    const int key = n->declId;
    const auto member = [&](State&& s, RegionId object, std::vector<int> refs) {
      Place p = field;
      p.refs = std::move(refs);
      if (object && key >= 0)
        p.region = u_.region(RegionKind::Field, object, key);
      const ir::Type* record = base ? typeOf(n->kids.front()) : nullptr;
      if (record && isPointerType(record))
        record = record->pointee;
      p.unionMember = record && record->isUnion;
      // The pointer members of a union are one pointer under several names.
      if (p.unionMember && p.region && isPointerType(p.type))
        p.region = u_.region(RegionKind::Field, object, kPointerOfUnion);
      if (p.region && record) {
        u_.setRecordSize(p.region, record->sizeBytes);
        if (record->isUnion)
          u_.setOverlapped(p.region);
      }
      out.push_back({std::move(s), std::move(p)});
    };
    if (!base || base->name == "CXXThisExpr") {
      member(std::move(st), frame_->self, {});
      return out;
    }
    std::vector<int> refs;
    declRefs(base, refs);
    const ir::Type* bt = typeOf(n->kids.front());
    if (isPointerType(bt) || isArrayType(bt)) {
      for (Out& o : eval(std::move(st), n->kids.front())) {
        if (access && !deref(o.state, o.value, n, base))
          continue;
        if (!access)
          pointerArith(o.state, n, base, o.value);
        const bool null = nullness(o.state, o.value) == Nullness::Null;
        member(std::move(o.state), null ? 0 : targetOf(o.value), refs);
      }
    } else {
      for (PlaceOut& b : place(std::move(st), base, access))
        member(std::move(b.state), b.place.region, refs);
    }
    if (n->nonZeroOffset) {
      for (const PlaceOut& p : out) {
        if (p.place.region)
          u_.setShifted(p.place.region);
      }
    }
    return out;
  }
  case K::ArraySubscript: {
    if (n->kids.size() < 2)
      break;
    const ir::Node* base = n->kids[0];
    const ir::Node* index = n->kids[1];
    const auto isBase = [&](const ir::Node* e) {
      return isPointerType(typeOf(e)) || isArrayType(typeOf(e));
    };
    if (!isBase(base) && isBase(index))
      std::swap(base, index);
    std::vector<int> refs;
    declRefs(base, refs);
    for (Out& i : eval(std::move(st), index)) {
      // An index the path knows to be one number names one element.
      long long at = -1;
      if (i.value.kind == Value::Kind::Int)
        at = i.value.bits >= 0 ? i.value.bits : -1;
      else if (const auto one = knownRange(i.state, i.value);
               one && one->lo == one->hi && one->lo >= 0 && one->lo < INT_MAX)
        at = one->lo;
      const auto element = [&](State&& s, RegionId object, const Value& pointer) {
        Place p;
        p.type = typeOf(n);
        p.name = exprText(n);
        p.refs = refs;
        if (object) {
          const Region r = u_.get(object);
          if (r.kind == RegionKind::Element && r.index >= 0)
            p.region = u_.region(RegionKind::Element, r.parent, 0, at < 0 ? -1 : r.index + at);
          else if (r.weak || at == 0)
            p.region = object;
          else
            p.region = u_.region(RegionKind::Element, object, 0, at);
          if (n->type && n->type->sizeBytes)
            u_.setStride(r.kind == RegionKind::Element && r.index >= 0 ? r.parent : object,
                         n->type->sizeBytes);
        }
        emit(s, &Hooks::onIndex, IndexEvent{n, pointer, i.value, access, written_.count(n) != 0});
        if (!access && at < 0 && isPointerValue(pointer) && intTypeOfValue(i.value) && n->type &&
            n->type->sizeBytes && !n->type->arraySize) {
          p.address = offsetPointer(s, "+", pointer, i.value, n->type->sizeBytes);
          if (p.address->isSym())
            s.facts[p.address->id].nullness = Nullness::NonNull;
        }
        out.push_back({std::move(s), std::move(p)});
      };
      const ir::Node* named = strip(base);
      if (isArrayType(typeOf(base)) &&
          !(named && named->kind == K::DeclRef && boundArray(named->declId))) {
        for (PlaceOut& b : place(i.state, base, access)) {
          const RegionId a = b.place.region;
          noteExtent(a, typeOf(base));
          const RegionId first = a ? u_.region(RegionKind::Element, a, 0, 0) : 0;
          element(std::move(b.state), first, first ? Value::address(first) : Value{});
        }
      } else {
        for (Out& b : eval(i.state, base)) {
          if (access && !deref(b.state, b.value, n, base))
            continue;
          if (!access && at != 0)
            pointerArith(b.state, n, base, b.value);
          const bool null = nullness(b.state, b.value) == Nullness::Null;
          element(std::move(b.state), null ? 0 : targetOf(b.value), b.value);
        }
      }
    }
    cap(out);
    return out;
  }
  case K::Unary:
    if (n->opSpelling == "*" && !n->kids.empty()) {
      for (Out& o : eval(std::move(st), n->kids.front())) {
        if (access && !deref(o.state, o.value, n, n->kids.front()))
          continue;
        Place p;
        p.type = typeOf(n);
        p.name = exprText(n);
        declRefs(n, p.refs);
        if (nullness(o.state, o.value) != Nullness::Null)
          p.region = targetOf(o.value);
        if (o.value.isSym() && isCharacter(p.type))
          p.through = o.value.id;
        out.push_back({std::move(o.state), std::move(p)});
      }
      return out;
    }
    break;
  case K::Cast:
    if (!n->kids.empty())
      return place(std::move(st), n->kids.back(), access);
    break;
  case K::Call:
    if (const auto [object, index] = subscriptOf(*n); object)
      return elementPlace(std::move(st), n, object, index);
    if (auto elements = elementReturned(st, n))
      return std::move(*elements);
    break;
  default:
    break;
  }
  unknown(eval(std::move(st), n));
  return out;
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

Outs Engine::eval(State st, const ir::Node* n) {
  Outs out;
  const auto one = [&](State&& s, const Value& v) {
    out.push_back({std::move(s), v});
    return std::move(out);
  };
  if (!n)
    return one(std::move(st), Value{});
  const auto loadFrom = [&](Places&& places) {
    for (PlaceOut& p : places) {
      const Value v = load(p.state, p.place, n);
      out.push_back({std::move(p.state), v});
    }
    return std::move(out);
  };
  switch (n->kind) {
  case K::ParenExpr:
  case K::ExprStmt:
  case K::Attributed:
  case K::MemberInit:
    if (n->kids.size() == 1)
      return eval(std::move(st), n->kids.front());
    break;
  case K::Unexposed:
    if (n->name == "CXXThisExpr")
      return one(std::move(st), Value::address(frame_->self));
    if (n->kids.size() == 1)
      return eval(std::move(st), n->kids.front());
    if (isControl(*n))
      return havocExpression(std::move(st), n);
    break;
  case K::IntegerLiteral: {
    const auto v = midend::literalValue(*n);
    const auto t = midend::intTypeOf(*n);
    if (v && t)
      return one(std::move(st),
                 Value::integer(midend::normalizeInt(static_cast<std::uint64_t>(*v), *t), *t));
    return one(std::move(st), fresh("(literal)", n->type));
  }
  case K::BoolLiteral:
    if (n->intValue)
      return one(std::move(st), Value::integer(*n->intValue, IntType{8, false, true}));
    break;
  case K::CharacterLiteral:
    if (const auto v = charValue(n->stringValue))
      return one(std::move(st),
                 Value::integer(*v, midend::intTypeOf(*n).value_or(IntType{8, true, false})));
    return one(std::move(st), fresh("(char)", n->type));
  case K::SizeOf:
    if (n->sizeValue)
      return one(std::move(st), Value::integer(*n->sizeValue, midend::intTypeOf(*n).value_or(
                                                                  IntType{64, false, false})));
    return one(std::move(st), fresh(exprText(n), n->type));
  case K::FloatingLiteral: {
    const Value v = fresh(exprText(n), n->type);
    u_.sym(v.id).source = n; // tells a zero literal
    if (n->floatValue == 0.0)
      taintZero(st, v, n);
    return one(std::move(st), v);
  }
  case K::ImplicitValueInit:
    return one(std::move(st), fresh(exprText(n), n->type));
  case K::NullLiteral:
    return one(std::move(st), Value::null());
  case K::StringLiteral: {
    const RegionId text = u_.region(RegionKind::Literal, 0, n->id);
    noteExtent(text, n->type);
    u_.setLiteral(text, n);
    return one(std::move(st), Value::address(u_.region(RegionKind::Element, text, 0, 0)));
  }
  case K::DeclRef: {
    if (n->type && n->type->canonicalKind == ir::Type::Kind::Function)
      return one(std::move(st), Value::address(u_.region(RegionKind::Literal, 0, -n->declId - 2)));
    if (options_.tu && options_.tu->arena && n->refId >= 0) {
      const ir::Node* d = options_.tu->arena->node(n->refId);
      if (d && d->kind == K::EnumConstant && d->intValue)
        return one(std::move(st), Value::integer(*d->intValue, kInt));
    }
    return loadFrom(place(std::move(st), n, true));
  }
  case K::MemberRef:
    return loadFrom(place(std::move(st), n, true));
  case K::ArraySubscript:
    if (!st.taint.text.empty() && n->kids.size() == 2 && isClassTable(n->kids.front()))
      return classTest(std::move(st), n);
    return loadFrom(place(std::move(st), n, true));
  case K::Unary:
    return evalUnary(std::move(st), n);
  case K::Binary:
    return evalBinary(std::move(st), n);
  case K::Conditional: {
    if (n->kids.size() < 3)
      break;
    for (CondOut& c : condition(std::move(st), n->kids[0], n)) {
      const ir::Node* arm = n->kids[c.truth ? 1 : 2];
      for (Out& o : eval(std::move(c.state), arm)) {
        if (isPointerType(n->type))
          o.value = asPointer(o.value, arm);
        o.value = convert(o.state, o.value, n->type);
        out.push_back(std::move(o));
      }
    }
    cap(out);
    return out;
  }
  case K::Cast: {
    if (n->kids.empty())
      break;
    if (isPointerType(n->type) && ir::isNullConstant(n))
      return one(std::move(st), Value::null());
    if (n->type && n->type->canonicalKind == ir::Type::Kind::Void)
      return evalUnread(std::move(st), n->kids.back());
    const auto root = rootOfConstant(n->kids.back());
    for (Out& o : eval(std::move(st), n->kids.back())) {
      const auto to = midend::intTypeOf(n->type);
      if (to)
        emit(o.state, &Hooks::onOperator, OperatorEvent{n, o.value, Value{}, n->type});
      o.value = to && root ? Value::integer(*root, *to) : convert(o.state, o.value, n->type);
      out.push_back(std::move(o));
    }
    return out;
  }
  case K::Call:
    return evalCall(std::move(st), n);
  case K::New:
    return evalNew(std::move(st), n);
  case K::Delete:
    return evalDelete(std::move(st), n);
  case K::Throw: {
    // As a statement exec() handles it; inside an expression the path leaves.
    Outs values = evalAll(std::move(st), n->kids);
    for (Out& o : values)
      escape(o.state, o.value);
    return values;
  }
  case K::Lambda: {
    out = evalAll(std::move(st), n->kids);
    for (Out& o : out) {
      escape(o.state, o.value);
      for (const ir::Node* r : n->refCaptures) {
        for (PlaceOut& p : place(o.state, r, false)) {
          escapeRegion(p.state, p.place.region);
          havoc(p.state, p.place.region);
          o.state = std::move(p.state);
        }
      }
      o.value = fresh("(lambda)", n->type);
    }
    return out;
  }
  case K::InitList:
  case K::Construct: {
    // Every element may keep its operand, not only the last one.
    out.push_back({std::move(st), Value{}});
    std::vector<Value> parts; // of the last path: where tainted data may sit
    for (const ir::Node* k : n->kids) {
      Outs next;
      for (Out& o : out) {
        for (Out& r : eval(std::move(o.state), k)) {
          escape(r.state, r.value);
          next.push_back(std::move(r));
        }
      }
      out = std::move(next);
      cap(out);
      if (!out.empty())
        parts.push_back(out.back().value);
    }
    for (Out& o : out) {
      if (n->kind == K::Construct)
        clobber(o.state);
      o.value = fresh("(object)", n->type);
      taintBuilt(o.state, o.value, parts);
    }
    return out;
  }
  default:
    break;
  }
  const ir::Node* builtin = n->kids.empty() ? nullptr : strip(n->kids.front());
  if (builtin && n->kids.size() > 1 && builtin->kind == K::DeclRef &&
      (builtin->name == "__builtin_va_start" || builtin->name == "__builtin_va_copy")) {
    for (PlaceOut& p : place(std::move(st), n->kids[1], true)) {
      havoc(p.state, p.place.region);
      out.push_back({std::move(p.state), Value{}});
    }
    return out;
  }
  out = evalAll(std::move(st), n->kids);
  for (Out& o : out) {
    escape(o.state, o.value);
    o.value = fresh(exprText(n), typeOf(n));
  }
  return out;
}

Outs Engine::evalUnary(State st, const ir::Node* n) {
  Outs out;
  const ir::Node* kid = n->kids.empty() ? nullptr : n->kids.front();
  const std::string& op = n->opSpelling;
  if (!kid) {
    out.push_back({std::move(st), fresh(op, n->type)});
    return out;
  }
  if (op == "*") {
    if (n->type && n->type->canonicalKind == ir::Type::Kind::Function)
      return eval(std::move(st), kid);
    for (PlaceOut& p : place(std::move(st), n, true)) {
      const Value v = load(p.state, p.place, n);
      out.push_back({std::move(p.state), v});
    }
    return out;
  }
  if (op == "&") {
    const ir::Node* target = strip(kid);
    if (target && target->type && target->type->canonicalKind == ir::Type::Kind::Function)
      return eval(std::move(st), kid);
    if (target && target->kind == K::Unary && target->opSpelling == "*" && !target->kids.empty())
      return eval(std::move(st), target->kids.front()); // &*p is p
    for (PlaceOut& p : place(std::move(st), kid, false)) {
      Value v;
      if (p.place.address) {
        v = *p.place.address;
      } else if (p.place.region) {
        if (p.place.decl >= 0) {
          eraseValue(p.state.fresh, p.place.decl);
          // A variable is an object of its own size.
          const ir::Type* t = p.place.type;
          if (t && t->sizeBytes && !isArrayType(t) && !isReferenceType(t))
            u_.setExtent(p.place.region, {t->sizeBytes, t->sizeBytes});
        }
        v = Value::address(p.place.region);
      } else {
        v = fresh("&" + p.place.name, n->type);
        p.state.facts[v.id].nullness = Nullness::NonNull;
      }
      out.push_back({std::move(p.state), v});
    }
    return out;
  }
  if (op == "++" || op == "--") {
    const bool prefix = isPrefix(*n);
    for (PlaceOut& p : place(std::move(st), kid, true)) {
      const Value old = load(p.state, p.place, n);
      const ir::Type* type = typeOf(kid);
      emit(p.state, &Hooks::onOperator, OperatorEvent{n, old, Value::integer(1, kInt)});
      if (isPointerType(type))
        pointerArith(p.state, n, kid, old);
      const Value next = arithmetic(p.state, op.substr(0, 1), old, Value::integer(1, kInt), type);
      assign(p.state, p.place, next, n, n, true);
      const Value result = prefix ? convert(p.state, next, type) : old;
      out.push_back({std::move(p.state), result});
    }
    return out;
  }
  for (Out& o : eval(std::move(st), kid)) {
    const Value a = o.value;
    if (op == "!") {
      if (const auto t = decideTruth(o.state, a)) {
        o.value = Value::integer(!*t, kInt);
      } else {
        o.value = Value::sym(u_.intern("!", {a}, kInt));
        if (!o.state.facts.find(o.value.id))
          o.state.facts[o.value.id].range = midend::IntRange{true, 0, 1};
      }
    } else if (op == "-" || op == "~" || op == "+") {
      std::optional<midend::FoldResult> folded;
      if (a.kind == Value::Kind::Int)
        folded = midend::foldUnary(op, a.bits, a.type);
      if (folded && folded->value) {
        o.value = Value::integer(*folded->value, folded->type);
      } else {
        const auto t = midend::intTypeOf(n->type);
        o.value = Value::sym(u_.intern(op, {a}, t));
        const auto ta = intTypeOfValue(a);
        if (const auto r = knownRange(o.state, a); r && ta) {
          const auto result = midend::unaryRange(op, midend::TypedRange{*ta, *r});
          if (result.value && !result.overflow)
            o.state.facts[o.value.id].range = result.value->range;
        }
      }
    } // else __extension__ and the like: the operand itself
    emit(o.state, &Hooks::onOperator, OperatorEvent{n, a, Value{}});
    out.push_back(std::move(o));
  }
  return out;
}

Outs Engine::evalBinary(State st, const ir::Node* n) {
  Outs out;
  const std::string& op = n->opSpelling;
  if (n->kids.size() < 2) {
    out = evalAll(std::move(st), n->kids);
    return out;
  }
  if (isAssignOp(op))
    return evalAssign(std::move(st), n);
  if (op == "&&" || op == "||") {
    for (CondOut& c : condition(std::move(st), n, n))
      out.push_back({std::move(c.state), Value::integer(c.truth, kInt)});
    return out;
  }
  for (Out& l : eval(std::move(st), n->kids[0])) {
    const Value a = l.value;
    for (Out& r : eval(std::move(l.state), n->kids[1])) {
      const Value b = r.value;
      State& s = r.state;
      if (op == ",") {
        out.push_back({std::move(s), b});
        continue;
      }
      emit(s, &Hooks::onOperator, OperatorEvent{n, a, b});
      if (op == "<<" || op == ">>")
        shifted(s, n->kids[0], b);
      if (isComparisonOp(op)) {
        Value x = isPointerValue(b) ? asPointer(a, n->kids[0]) : a;
        Value y = isPointerValue(a) ? asPointer(b, n->kids[1]) : b;
        if (op == ">" || op == ">=")
          std::swap(x, y);
        const CmpOp base = op == "==" || op == "!=" ? CmpOp::Eq
                           : op == "<" || op == ">" ? CmpOp::Lt
                                                    : CmpOp::Le;
        Value v;
        if (const auto known = decide(s, base, x, y)) {
          v = Value::integer(op == "!=" ? !*known : *known, kInt);
        } else {
          v = Value::sym(u_.intern(op, {a, b}, kInt));
          if (!s.facts.find(v.id))
            s.facts[v.id].range = midend::IntRange{true, 0, 1};
        }
        out.push_back({std::move(s), v});
        continue;
      }
      if (op == "/" || op == "%")
        divide(s, n, n->kids[1], b);
      if (op == "+" || op == "-") {
        // p + n, n + p, p - n, p - q: a null pointer operand with a non-zero other.
        const auto zero = [&](const Value& x) {
          const auto r = isPointerValue(x) ? std::nullopt : knownRange(s, x);
          return r && r->lo == 0 && r->hi == 0;
        };
        const bool both = nullness(s, a) == Nullness::Null && nullness(s, b) == Nullness::Null;
        if (isPointerType(typeOf(n->kids[0])) && !zero(b) && !both)
          pointerArith(s, n, n->kids[0], a);
        if (isPointerType(typeOf(n->kids[1])) && !zero(a) && !both)
          pointerArith(s, n, n->kids[1], b);
      }
      const Value v = arithmetic(s, op, a, b, n->type);
      out.push_back({std::move(s), v});
    }
    cap(out);
  }
  return out;
}

void Engine::pointerArith(const State& st, const ir::Node* n, const ir::Node* expr,
                          const Value& pointer) {
  if (ir::isNullConstant(expr))
    return; // offsetof and similar idioms spell the null out
  PointerArithEvent e;
  e.node = n;
  e.pointer = pointer;
  e.name = exprText(expr);
  declRefs(expr, e.decls);
  emit(st, &Hooks::onPointerArith, e);
}

/// Reports through the hook. A certain trap does not end the path, so that
/// every such division is reported; afterwards an unknown divisor is nonzero.
void Engine::divide(State& st, const ir::Node* n, const ir::Node* divisorExpr, const Value& d) {
  const bool floating = isFloatType(n->type);
  if (!floating && !midend::intTypeOf(n->type))
    return;
  DivideEvent e;
  e.node = n;
  e.divisor = d;
  e.name = exprText(divisorExpr);
  declRefs(divisorExpr, e.decls);
  e.floating = floating;
  emit(st, &Hooks::onDivide, e);
  if (d.isSym() && !floating)
    exclude(st, d, 0); // the program survived it
}

void Engine::shifted(State& st, const ir::Node* left, const Value& amount) {
  while (left && !left->type && left->kids.size() == 1)
    left = left->kids.front();
  const auto type = midend::intTypeOf(left ? left->type : nullptr);
  if (type && amount.isSym()) // the program survived it
    restrict(st, amount, 0, midend::promoteType(*type).width - 1, false, true, true);
}

Outs Engine::evalAssign(State st, const ir::Node* n) {
  Outs out;
  const ir::Node* lhs = n->kids[0];
  const ir::Node* rhs = n->kids[1];
  std::string op = n->opSpelling;
  op.pop_back(); // "" for plain assignment
  for (Out& r : eval(std::move(st), rhs)) {
    for (PlaceOut& p : place(std::move(r.state), lhs, true)) {
      Value v = r.value;
      if (!op.empty()) {
        const Value old = load(p.state, p.place, n);
        emit(p.state, &Hooks::onOperator, OperatorEvent{n, old, v});
        const ir::Type* computed = n->type;
        if (op == "/" || op == "%")
          divide(p.state, n, rhs, v);
        if (op == "<<" || op == ">>")
          shifted(p.state, lhs, v);
        // Computed in the common type, then converted back by the store.
        if (!isPointerType(p.place.type)) {
          const auto ta = intTypeOfValue(old), tb = intTypeOfValue(v);
          ir::Type common;
          if (ta && tb) {
            const IntType c =
                op == "<<" || op == ">>" ? midend::promoteType(*ta) : midend::commonType(*ta, *tb);
            common.canonicalKind = ir::Type::Kind::Int;
            common.bitWidth = c.width;
            common.isSigned = c.isSigned;
            computed = &common;
            v = arithmetic(p.state, op, old, v, computed);
          } else {
            v = arithmetic(p.state, op, old, v, computed);
          }
        } else {
          if (!(v.kind == Value::Kind::Int && v.bits == 0))
            pointerArith(p.state, n, lhs, old);
          v = arithmetic(p.state, op, old, v, p.place.type);
        }
      }
      assign(p.state, p.place, v, n, rhs, !op.empty());
      if (op.empty())
        noteReallocOverwrite(p.state, p.place, v, lhs, rhs, n);
      const Value result = convert(p.state, v, p.place.type);
      out.push_back({std::move(p.state), result});
    }
  }
  cap(out);
  return out;
}

void Engine::noteReallocOverwrite(State& st, const Place& p, const Value& v, const ir::Node* lhs,
                                  const ir::Node* rhs, const ir::Node* node) {
  const ir::Node* call = strip(rhs);
  while (call && call->kind == K::Cast && !call->kids.empty())
    call = strip(call->kids.back());
  if (!call || call->kind != K::Call || call->kids.size() < 2 || !v.isSym())
    return;
  PendingRealloc* pending = st.reallocs.find(v.id);
  if (!pending || exprText(lhs) != exprText(call->kids[1]))
    return;
  // A local variable may be a copy of a pointer the caller still holds.
  if (p.decl >= 0 && locals_.count(p.decl) && u_.rootKind(pending->old) != RegionKind::Heap)
    return;
  pending->overwrote = node;
}

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

namespace {

struct Arguments {
  State state;
  std::vector<Value> values;
  std::vector<Place> refs;          ///< parallel: places bound to references
  const ir::Node* target = nullptr; ///< the body that runs, when known
  RegionId self = 0;                ///< its object
};

/// The parameters of a function definition.
std::vector<const ir::Node*> parametersOf(const ir::Node& fn) {
  std::vector<const ir::Node*> out;
  for (const ir::Node* k : fn.kids) {
    if (k && k->kind == K::ParmVar)
      out.push_back(k);
  }
  return out;
}

} // namespace

Outs Engine::evalConstruct(State st, const ir::Node* n, const ir::Node& ctor) {
  const std::vector<const ir::Node*> params = parametersOf(ctor);
  std::vector<Arguments> paths;
  paths.push_back({std::move(st), {}, {}});
  for (size_t i = 0; i < n->kids.size(); ++i) {
    const bool byRef = i < params.size() && isReferenceType(params[i]->type);
    std::vector<Arguments> next;
    for (Arguments& a : paths) {
      if (byRef) {
        for (PlaceOut& p : place(std::move(a.state), n->kids[i], true)) {
          Arguments b{std::move(p.state), a.values, a.refs};
          b.values.push_back(p.place.region ? Value::address(p.place.region) : Value{});
          b.refs.push_back(p.place);
          next.push_back(std::move(b));
        }
      } else {
        for (Out& o : eval(std::move(a.state), n->kids[i])) {
          Arguments b{std::move(o.state), a.values, a.refs};
          b.values.push_back(o.value);
          b.refs.push_back({});
          next.push_back(std::move(b));
        }
      }
    }
    paths = std::move(next);
    if (paths.size() > options_.limits.forks) {
      paths.erase(paths.begin() + options_.limits.forks, paths.end());
      truncate();
    }
  }
  // The object is built in a temporary and copied to where it is wanted.
  const RegionId self = u_.region(RegionKind::Local, 0, -16 - n->id);
  noteCreated(self, n->type);
  Outs out;
  for (Arguments& a : paths) {
    havoc(a.state, self);
    Value object;
    object.kind = Value::Kind::Aggregate;
    object.id = self;
    if (auto done = exploreCall(a.state, n, ctor, a.values, a.refs, self)) {
      for (Out& o : *done) {
        // What a library's object keeps is not followed through its internals.
        if (ctor.isSystemHeader)
          taintBuilt(o.state, object, a.values);
        escapeContents(o.state, self); // its destructor may release them
        o.value = object;
        out.push_back(std::move(o));
      }
    } else {
      for (size_t i = 0; i < a.values.size(); ++i)
        escape(a.state, a.values[i]);
      clobber(a.state, true);
      const Value v = fresh("(object)", n->type);
      taintBuilt(a.state, v, a.values);
      out.push_back({std::move(a.state), v});
    }
  }
  cap(out);
  return out;
}

Outs Engine::evalCall(State st, const ir::Node* n) {
  Outs out;
  // A copy of a container has the elements of the original.
  if (n->kids.size() == 1 && isContainerType(n->type)) {
    const ir::Node* source = strip(n->kids.front());
    if (source && source->kind == K::DeclRef && isContainerType(source->type)) {
      for (PlaceOut& p : place(std::move(st), source, true)) {
        Value copy;
        if (p.place.region) {
          copy.kind = Value::Kind::Aggregate;
          copy.id = p.place.region;
        } else {
          copy = fresh(source->name, n->type);
        }
        out.push_back({std::move(p.state), copy});
      }
      return out;
    }
  }
  if (const ir::Node* callee = n->kids.empty() ? nullptr : strip(n->kids.front());
      callee && callee->kind == K::MemberRef && callee->name.empty() && !callee->kids.empty()) {
    const ir::Type* object = typeOf(callee->kids.front());
    if (object && isContainerType(isPointerType(object) ? object->pointee : object)) {
      if (auto done = containerCall(st, n, callee))
        return std::move(*done);
    }
  }
  if (options_.program && n->declId >= 0) {
    if (const ir::Node* ctor = bodyOf(n->declId, {}))
      return evalConstruct(std::move(st), n, *ctor);
  }
  // Copying plain data (`T b = a;`, a struct passed by value) is no call: the
  // copy holds what the original held.
  if (n->kids.size() == 1 && n->type && n->type->isPod && isRecordType(n->type) &&
      !operatorOf(*n)) {
    const ir::Node* source = strip(n->kids.front());
    const ir::Type* from = source ? typeOf(source) : nullptr;
    if (from && isRecordType(from) && Program::recordName(from) == Program::recordName(n->type))
      return eval(std::move(st), n->kids.front());
  }
  if (n->kids.empty()) {
    out.push_back({std::move(st), fresh("(call)", n->type)});
    return out;
  }
  if (const ir::Node* op = operatorOf(*n))
    return evalOperatorCall(std::move(st), n, op);
  const ir::Node* calleeExpr = n->kids.front();
  const ir::Node* callee = strip(calleeExpr);
  const ir::Type* type = functionType(callee);

  std::vector<Arguments> paths;
  const bool named = isFunctionName(callee);
  // `T x(a, b)`: a constructor call lists only its arguments.
  const bool construct =
      !named && !type && isRecordType(n->type) && !(callee && callee->kind == K::MemberRef);
  if (construct)
    callee = nullptr;
  // A method (only fields have a name).
  const bool isMethod = callee && callee->kind == K::MemberRef && callee->name.empty();
  const ir::Node* method = isMethod ? bodyOf(callee->declId, {}) : nullptr;
  const ir::Node* object =
      isMethod && !callee->kids.empty() ? strip(callee->kids.front()) : nullptr;
  // On this object the dynamic type is not known: a virtual stays unknown.
  const bool implicit = isMethod && (!object || object->name == "CXXThisExpr");
  if (named || construct) {
    paths.push_back({std::move(st), {}, {}});
    if (named)
      paths.back().target = bodyOf(callee->declId, callee->name);
  } else if (implicit && method && !method->isVirtual) {
    paths.push_back({std::move(st), {}, {}, method, frame_->self});
  } else if (isMethod && !callee->kids.empty()) {
    // The object is dereferenced and may be modified.
    const ir::Node* base = callee->kids.front();
    // A virtual call reaches the body of the class the object was made with;
    // of an object of unknown class it may reach any.
    const bool dynamic = options_.program && (options_.program->isVirtualMethod(callee->declId) ||
                                              (method && method->isVirtual));
    const auto add = [&](State&& s, RegionId self) {
      const ir::Node* target = method;
      if (dynamic) {
        const std::string made = self ? dynamicType(self) : std::string();
        target = made.empty() ? nullptr : options_.program->overrider(made, callee->declId);
      } else if (method && method->isVirtual) {
        target = nullptr;
      }
      if (!target)
        handOver(s, self);
      paths.push_back({std::move(s), {}, {}, self ? target : nullptr, self});
    };
    if (isPointerType(typeOf(base))) {
      for (Out& o : eval(std::move(st), base)) {
        if (!deref(o.state, o.value, callee, base))
          continue;
        const RegionId self = targetOf(o.value);
        add(std::move(o.state), self);
      }
    } else {
      for (PlaceOut& p : place(std::move(st), base, true))
        add(std::move(p.state), p.place.region);
    }
  } else {
    // Through a function pointer.
    for (Out& o : eval(std::move(st), calleeExpr)) {
      if (isPointerValue(o.value) && !deref(o.state, o.value, n, calleeExpr))
        continue;
      const ir::Node* target = nullptr;
      if (options_.program && o.value.kind == Value::Kind::Addr) {
        const Region& r = u_.get(o.value.id); // a function's address
        if (r.kind == RegionKind::Literal && r.key <= -2)
          target = bodyOf(-r.key - 2, {});
      }
      paths.push_back({std::move(o.state), {}, {}, target, 0});
    }
  }

  for (size_t i = construct ? 0 : 1; i < n->kids.size(); ++i) {
    const ir::Node* arg = n->kids[i];
    const ir::Type* param =
        type && i > 0 && i - 1 < type->paramTypes.size() ? type->paramTypes[i - 1] : nullptr;
    // Without a signature, a variable not converted to its value is bound to
    // a reference.
    const bool bare = arg && (arg->kind == K::DeclRef || arg->kind == K::MemberRef ||
                              arg->kind == K::ArraySubscript);
    const bool plainRef = param ? isReferenceType(param) && !isConstTarget(param) : bare;
    const bool constRef = isReferenceType(param) && isConstTarget(param);
    const bool lvalue =
        arg && (strip(arg)->kind == K::DeclRef || strip(arg)->kind == K::MemberRef ||
                strip(arg)->kind == K::ArraySubscript);
    std::vector<Arguments> next;
    for (Arguments& a : paths) {
      // An explored callee binds its references to the places themselves.
      const std::vector<const ir::Node*> params =
          a.target ? parametersOf(*a.target) : std::vector<const ir::Node*>{};
      const bool byRef = a.target && i > 0 && i - 1 < params.size()
                             ? isReferenceType(params[i - 1]->type) && (plainRef || lvalue)
                             : plainRef;
      if (byRef) {
        for (PlaceOut& p : place(std::move(a.state), arg, true)) {
          Arguments b{std::move(p.state), a.values, a.refs, a.target, a.self};
          b.values.push_back(p.place.region ? Value::address(p.place.region) : Value{});
          b.refs.push_back(p.place);
          next.push_back(std::move(b));
        }
      } else {
        for (Out& o :
             constRef ? evalUnread(std::move(a.state), arg) : eval(std::move(a.state), arg)) {
          Arguments b{std::move(o.state), a.values, a.refs, a.target, a.self};
          b.values.push_back(o.value);
          b.refs.push_back({});
          next.push_back(std::move(b));
        }
      }
    }
    paths = std::move(next);
    if (paths.size() > options_.limits.forks) {
      paths.erase(paths.begin() + options_.limits.forks, paths.end());
      truncate();
    }
  }

  for (Arguments& a : paths)
    append(out,
           applyCall(std::move(a.state), n, callee, std::move(a.values), a.refs, a.target, a.self));
  cap(out);
  return out;
}

Outs Engine::evalUnread(State st, const ir::Node* arg) {
  const ir::Node* n = strip(arg);
  const bool lvalue =
      n && (n->kind == K::DeclRef || n->kind == K::MemberRef || n->kind == K::ArraySubscript) &&
      !(n->type && n->type->canonicalKind == ir::Type::Kind::Function);
  if (!lvalue)
    return eval(std::move(st), arg);
  Outs out;
  for (PlaceOut& p : place(std::move(st), n, true)) {
    const RegionId r = p.place.region;
    const Value* v = r ? p.state.store.find(r) : nullptr;
    Value value;
    if (r && (v ? v->kind == Value::Kind::Uninit : unwritten(p.state, r))) {
      if (p.place.decl >= 0)
        eraseValue(p.state.fresh, p.place.decl);
    } else {
      value = load(p.state, p.place, n);
    }
    out.push_back({std::move(p.state), value});
  }
  return out;
}

/// Unknown code works on `object`: it may write it and keep what it holds.
void Engine::handOver(State& st, RegionId object) {
  if (!object)
    return;
  escapeContents(st, object);
  havoc(st, object);
}

/// An overloaded operator. libclang lists the operands and the operator in
/// source order, so the callee is not the first child.
Outs Engine::evalOperatorCall(State st, const ir::Node* n, const ir::Node* op) {
  if (const auto [container, index] = subscriptOf(*n); container) {
    Outs out;
    for (PlaceOut& p : elementPlace(std::move(st), n, container, index)) {
      const Value v = element(p.state, p.place.region, n);
      out.push_back({std::move(p.state), v});
    }
    return out;
  }
  std::vector<const ir::Node*> operands;
  for (const ir::Node* k : n->kids) {
    if (k && strip(k) != op)
      operands.push_back(k);
  }
  const ir::Type* type = functionType(op);
  const size_t params = type ? type->paramTypes.size() : 0;
  // A member operator has no parameter for its object.
  const size_t object = params < operands.size() ? 1 : 0;

  std::vector<State> states;
  states.push_back(std::move(st));
  std::vector<Value> values; // of the last path, for taint
  for (size_t i = 0; i < operands.size(); ++i) {
    const ir::Type* param =
        type && i >= object && i - object < params ? type->paramTypes[i - object] : nullptr;
    const bool written = i < object || (isReferenceType(param) && !isConstTarget(param));
    std::vector<State> next;
    for (State& s : states) {
      if (written) {
        for (PlaceOut& p : place(std::move(s), operands[i], true)) {
          handOver(p.state, p.place.region);
          if (values.size() == i)
            values.push_back(p.place.region ? Value::address(p.place.region) : Value{});
          next.push_back(std::move(p.state));
        }
      } else {
        for (Out& o : eval(std::move(s), operands[i])) {
          if (values.size() == i)
            values.push_back(o.value);
          if (!isConstTarget(param))
            escape(o.state, o.value);
          next.push_back(std::move(o.state));
        }
      }
    }
    states = std::move(next);
    if (states.size() > options_.limits.forks) {
      states.erase(states.begin() + options_.limits.forks, states.end());
      truncate();
    }
  }
  Outs out;
  if (op->isNoReturn)
    return out;
  for (State& s : states) {
    clobber(s);
    const Value v = fresh(op->name, n->type);
    testOfOperator(s, op->name, values, v);
    taintOperator(s, n, op->name, operands, values, v);
    out.push_back({std::move(s), v});
  }
  return out;
}

Outs Engine::applyCall(State st, const ir::Node* call, const ir::Node* callee,
                       std::vector<Value> args, const std::vector<Place>& refs,
                       const ir::Node* target, RegionId self) {
  // Member functions and constructors are sinks of tainted data too.
  if (callee && callee->kind == K::MemberRef && !callee->method.empty()) {
    emit(st, &Hooks::onCall, CallEvent{call, "." + callee->method, args});
  } else if (!callee && call->type) {
    emit(st, &Hooks::onCall, CallEvent{call, "new:" + call->type->spelling, args});
  }
  const std::string name = callee ? callee->name : std::string();
  const FunctionModel* model = modelOf(call, callee, args, target);
  const bool stops = (model && model->noReturn) || (callee && callee->isNoReturn);
  if (!stops && isFunctionName(callee) && !name.empty())
    emit(st, &Hooks::onCall, CallEvent{call, name, args});

  // A function of the program says itself what happens to taint: its body is
  // followed. What is in a system header keeps what is known of its name too.
  TaintPlan plan;
  bool planned = false;
  if (!model && !stops && (!target || target->isSystemHeader)) {
    if (const auto answer = testOfInput(st, call, callee, name, args, self)) {
      Outs out;
      out.push_back({std::move(st), *answer});
      return out;
    }
  }
  // `unref` is unknown code: whether it frees depends on who else holds it.
  const bool counted = target && !model && !stops && options_.program &&
                       options_.program->wrappers().releasesReference(*target);
  if (counted)
    handOver(st, self);
  if (target && !model && !stops && !counted) {
    if (target->isSystemHeader) {
      plan = taintBefore(st, call, callee, name, args, self);
      planned = true;
    }
    if (auto done = exploreCall(st, call, *target, args, refs, self)) {
      for (Out& o : *done)
        taintAfter(o.state, plan, o.value);
      return std::move(*done);
    }
    handOver(st, self); // not explored: the object may have changed
  }
  if (!planned)
    plan = taintBefore(st, call, callee, name, args, self);
  Outs out = applyEffects(std::move(st), call, callee, std::move(args), refs, target);
  if (!plan.steps.empty()) {
    for (Out& o : out)
      taintAfter(o.state, plan, o.value);
  }
  return out;
}

WrapperFacts* Engine::wrapperFacts() const {
  return options_.program ? &options_.program->wrappers() : options_.facts;
}

const FunctionModel* Engine::modelOf(const ir::Node* call, const ir::Node* callee,
                                     const std::vector<Value>& args, const ir::Node* target) const {
  // A static function of the unit is not the library's function of that name.
  if (!isFunctionName(callee) || (target && target->isInternal))
    return nullptr;
  const FunctionModel* model = findModel(callee->name);
  // Libraries and configured names speak for bodies that are not there.
  if (!model && !target) {
    model = findExternalModel(callee->name, options_.models);
    if (!model && options_.tu)
      model = releaseByDeclaration(callee->name, functionType(callee), *options_.tu);
  }
  // A function of the program that shares a name with a system call.
  if (model &&
      ((model->usesHandle && !args.empty() && isPointerValue(args[0])) ||
       (model->handle && model->allocates != Family::None && !midend::intTypeOf(call->type))))
    return nullptr;
  return model;
}

Outs Engine::applyEffects(State st, const ir::Node* call, const ir::Node* callee,
                          std::vector<Value> args, const std::vector<Place>& refs,
                          const ir::Node* target) {
  Outs out;
  const ir::Type* type = functionType(callee);
  const std::string name = callee ? callee->name : std::string();
  const FunctionModel* model = modelOf(call, callee, args, target);
  const auto done = [&](State&& s, const Value& v) {
    out.push_back({std::move(s), v});
    return std::move(out);
  };
  const auto result = [&](const std::string& op) {
    const Value v = fresh(op, call->type);
    SymInfo& info = u_.sym(v.id);
    info.args = args;
    info.source = call;
    info.origin = v.id;
    // strchr(s, '\0') finds the terminator.
    const bool found = (name == "strchr" || name == "strrchr") && args.size() > 1 &&
                       args[1].kind == Value::Kind::Int && args[1].bits == 0;
    const bool summary =
        callee && options_.nullReturners && options_.nullReturners->count(callee->declId);
    info.mayBeNull = info.pointer && !found && !(model && model->neverNull) &&
                     ((model && model->mayReturnNull) || summary);
    return v;
  };
  if ((model && model->noReturn) || (callee && callee->isNoReturn))
    return out; // the path ends here

  const auto argExpr = [&](size_t i) -> const ir::Node* { return call->kids[i + 1]; };
  const auto param = [&](size_t i) -> const ir::Type* {
    return type && i < type->paramTypes.size() ? type->paramTypes[i] : nullptr;
  };

  for (unsigned required = target ? 0 : requiredPointers(name), i = 0; required;
       required >>= 1, ++i) {
    if ((required & 1) && i < args.size() && i + 1 < call->kids.size() && isPointerValue(args[i]))
      deref(st, args[i], call, argExpr(i), true);
  }

  if (model) {
    if (model->stream >= 0 && static_cast<size_t>(model->stream) < args.size() &&
        isPointerValue(args[model->stream]))
      deref(st, args[model->stream], call, argExpr(model->stream), true);
    if (model->usesHandle && !args.empty() && args[0].isSym()) {
      DerefEvent e;
      e.node = call;
      e.pointer = args[0];
      e.target = targetOf(args[0]);
      e.name = exprText(argExpr(0));
      declRefs(argExpr(0), e.decls);
      emit(st, &Hooks::onHandleUse, e);
    }
    if (name == "printf" || name == "fprintf")
      readPrinted(st, call, args);
    if (model->releases != Family::None) {
      const size_t at = static_cast<size_t>(model->releasedArg);
      if (at >= args.size() || at + 1 >= call->kids.size())
        return done(std::move(st), result(name));
      if (model->releasesByName) {
        releaseNamed(st, args[at], call, argExpr(at));
        return done(std::move(st), result(name));
      }
      if (isResource(model->releases) && model->releases != Family::Mapping &&
          isPointerValue(args[at])) {
        // Closing a closed stream is DOUBLE_FREE's report, not a use as well.
        const Object* o = st.objects.find(targetOf(args[at]));
        if (!o || o->status != Object::Status::Freed)
          deref(st, args[at], call, argExpr(at), true);
      }
      if (model->releasesPointee)
        releasePointee(st, args[at], model->releases, call, argExpr(at));
      else
        release(st, args[at], model->releases, call, argExpr(at));
      return done(std::move(st), result(name));
    }
    if (model->readsArguments) {
      // A null pointer is wrong unless the call may touch nothing at all.
      const int bound = boundingArgument(name);
      const bool touches = bound < 0 || (static_cast<size_t>(bound) < args.size() &&
                                         nullness(st, args[bound]) == Nullness::NonNull);
      for (size_t i = 0; i < args.size() && i + 1 < call->kids.size(); ++i) {
        if (isPointerValue(args[i]) && (touches || nullness(st, args[i]) != Nullness::Null))
          deref(st, args[i], call, argExpr(i), true);
      }
    }
    if (model->allocates != Family::None) {
      // fdopen takes the descriptor over.
      if ((name == "fdopen" || name == "_wfdopen") && !args.empty())
        escape(st, args[0]);
      // mmap and alloca do not return null.
      const Value v = allocate(st, call, model->allocates,
                               model->neverNull || model->allocates == Family::Mapping ||
                                   model->allocates == Family::Stack);
      if (model->sizeArg >= 0 && static_cast<size_t>(model->sizeArg) < args.size()) {
        const bool counted =
            model->countArg >= 0 && static_cast<size_t>(model->countArg) < args.size();
        noteSize(st, v, args[model->sizeArg],
                 counted ? args[model->countArg] : Value::integer(1, kInt));
      }
      if ((name == "malloc" || model->allocates == Family::Stack) && args.size() == 1)
        noteSize(st, v, args[0], Value::integer(1, kInt));
      else if (name == "calloc" && args.size() == 2) {
        noteSize(st, v, args[0], args[1]);
        if (const RegionId block = u_.sym(v.id).region)
          st.strings[block] = StringFact{0, 0, 0};
      } else if ((name == "strdup" || name == "_strdup" || name == "wcsdup") && args.size() == 1 &&
                 isPointerValue(args[0])) {
        noteDuplicate(st, v, argExpr(0), args[0], name == "wcsdup" ? pointeeBytes(argExpr(0)) : 1);
      }
      return done(std::move(st), v);
    }
    if (model->reallocates && !args.empty()) {
      const Value old = args[0];
      const bool had = nullness(st, old) != Nullness::Null;
      const RegionId target = had ? targetOf(old) : 0;
      PendingRealloc pending;
      if (target) {
        if (const Object* o = st.objects.find(target))
          pending.before = *o;
        pending.old = target;
        release(st, old, Family::Malloc, call, argExpr(0));
      }
      const Value v = allocate(st, call, Family::Malloc, model->neverNull);
      if (args.size() == 2)
        noteSize(st, v, args[1], Value::integer(1, kInt));
      std::erase_if(st.uninit,
                    [&](RegionId r) { return r == u_.sym(v.id).region; }); // contents copied
      // One that cannot fail leaves no old block to go back to.
      if (pending.old && !model->neverNull)
        st.reallocs[v.id] = pending;
      return done(std::move(st), v);
    }
    if (!model->keepsArguments) {
      const TransferModel* transfer = findTransfer(name);
      if (transfer && transfer->op == Transfer::Length && args.size() == 1) {
        const long long width = transfer->wide ? pointeeBytes(argExpr(0)) : 1;
        return done(std::move(st), stringLength(st, call, argExpr(0), args[0], width));
      }
      const auto written = stringEffect(st, name, call, args);
      if (!model->pure) {
        for (size_t i = 0; i < args.size(); ++i) {
          const Value v = args[i];
          if (!isPointerValue(v) || nullness(st, v) == Nullness::Null || isConstTarget(param(i)))
            continue;
          if (const RegionId target = targetOf(v)) {
            // A length may reach past the element the pointer names.
            const Region r = u_.get(target);
            havoc(st, r.kind == RegionKind::Element ? r.parent : target);
          }
        }
        if (name == "memcpy" || name == "memmove") {
          if (args.size() > 1) {
            const auto unwrittenBefore = st.uninit;
            escape(st, args[1]);         // pointers inside are copied
            st.uninit = unwrittenBefore; // the source is only read
          }
        }
      }
      apply(st, written);
      if (model->returnsFirst && !args.empty()) {
        if (!model->mayReturnNull)
          return done(std::move(st), args[0]);
        const Value v = result(name); // fgets: the buffer or null
        u_.sym(v.id).region = isPointerValue(args[0]) ? targetOf(args[0]) : 0;
        return done(std::move(st), v);
      }
      if (name == "abs" && args.size() == 1 && args[0].kind == Value::Kind::Int) {
        const long long x = midend::normalizeInt(static_cast<std::uint64_t>(args[0].bits), kInt);
        const auto f = midend::foldUnary("-", x, kInt);
        if (x >= 0)
          return done(std::move(st), Value::integer(x, kInt));
        if (f.value)
          return done(std::move(st), Value::integer(*f.value, kInt));
      }
      return done(std::move(st), result(name));
    }
  }

  // A `const T*` parameter is there to be read.
  for (size_t i = 0; i < args.size() && i + 1 < call->kids.size(); ++i) {
    const ir::Type* t = param(i);
    if ((!args[i].isSym() && args[i].kind != Value::Kind::Addr) || !isConstTarget(t) ||
        !t->pointee || t->pointee->canonicalKind == ir::Type::Kind::Void)
      continue;
    // `&p[0]` reads the freed block as much as `p` does.
    const Object* o = st.objects.find(u_.rootOf(targetOf(args[i])));
    if (o && o->status == Object::Status::Freed)
      deref(st, args[i], call, argExpr(i), true);
  }

  // Unknown code: whatever it can reach may change or be kept.
  const bool takes = model && model->takesArguments;
  for (size_t i = 0; i < args.size(); ++i) {
    noteHanded(st, args[i], !target); // a body in this file does its checking here
    if (i < refs.size() && refs[i].region && !isConstTarget(param(i))) {
      escapeRegion(st, refs[i].region);
      havoc(st, refs[i].region);
    } else if (takes || !isConstTarget(param(i))) {
      escape(st, args[i]);
    }
  }
  clobber(st, target != nullptr);
  const Value v = result(name.empty() ? "(call)" : name);
  return done(std::move(st), v);
}

void Engine::noteHanded(State& st, const Value& v, bool unseen) {
  if (unseen && v.isSym()) {
    const SymId origin = u_.sym(v.id).origin;
    if (origin && u_.sym(origin).mayBeNull)
      st.facts[origin].handed = true;
  } else if (v.kind == Value::Kind::Addr) {
    const Region& root = u_.get(u_.rootOf(v.id));
    if (root.kind == RegionKind::Local || root.kind == RegionKind::Global)
      forgetOutcomes(st, root.key, -1);
  }
}

/// `%s` reads what it is given.
void Engine::readPrinted(State& st, const ir::Node* call, const std::vector<Value>& args) {
  for (size_t i = 1; i < args.size() && i + 1 < call->kids.size(); ++i) {
    if (!args[i].isSym() || !isPointerValue(args[i]))
      continue;
    const ir::Type* t = typeOf(call->kids[i + 1]);
    if (!t || !t->pointee || t->pointee->sizeBytes != 1)
      continue;
    const Object* o = st.objects.find(targetOf(args[i]));
    if (o && o->status == Object::Status::Freed)
      deref(st, args[i], call, call->kids[i + 1], true);
  }
}

Outs Engine::evalNew(State st, const ir::Node* n) {
  Outs out = evalAll(std::move(st), {});
  struct Partial {
    State state;
    std::vector<Value> values;
  };
  std::vector<Partial> paths;
  paths.push_back({std::move(out.front().state), {}});
  bool nothrow = false;
  for (const ir::Node* k : n->kids) {
    const ir::Node* s = strip(k);
    if (s && s->kind == K::DeclRef && s->name == "nothrow")
      nothrow = true;
    std::vector<Partial> next;
    for (Partial& p : paths) {
      for (Out& o : eval(std::move(p.state), k)) {
        Partial q{std::move(o.state), p.values};
        q.values.push_back(o.value);
        next.push_back(std::move(q));
      }
    }
    paths = std::move(next);
  }
  out.clear();
  for (Partial& p : paths) {
    if (n->isPlacement) {
      const Value where = p.values.empty() ? fresh("(placement)", n->type) : p.values.front();
      for (size_t i = 1; i < p.values.size(); ++i)
        escape(p.state, p.values[i]);
      out.push_back({std::move(p.state), where});
      continue;
    }
    if (n->isArrayForm && !p.values.empty() && intTypeOfValue(p.values.front()))
      emit(p.state, &Hooks::onSize, SizeEvent{n, n->kids.front(), p.values.front()});
    bool shared = false;
    Value built; // the object an explored constructor made
    for (const Value& v : p.values) {
      shared = shared || isPointerValue(v);
      if (options_.program && !n->isArrayForm && v.kind == Value::Kind::Aggregate &&
          u_.get(v.id).kind == RegionKind::Local && u_.get(v.id).key <= -16)
        built = v;
      else
        escape(p.state, v);
    }
    const Value v = allocate(p.state, n, n->isArrayForm ? Family::NewArray : Family::New, !nothrow);
    if (!n->isArrayForm && n->type && v.isSym())
      noteCreated(u_.sym(v.id).region, n->type->pointee);
    if (built.kind == Value::Kind::Aggregate)
      store(p.state, Place{u_.sym(v.id).region, n->type ? n->type->pointee : nullptr}, built);
    // new T[n]: the size expression is the first operand that is an integer.
    if (n->isArrayForm && n->type && n->type->pointee && n->type->pointee->sizeBytes &&
        !p.values.empty() && intTypeOfValue(p.values.front()))
      noteSize(p.state, v, p.values.front(), Value::integer(n->type->pointee->sizeBytes, kInt));
    if (!n->isArrayForm && n->type && n->type->pointee && n->type->pointee->sizeBytes)
      noteSize(p.state, v, Value::integer(1, kInt),
               Value::integer(n->type->pointee->sizeBytes, kInt));
    // A constructor given a pointer (often `this`) may register the object.
    if (shared && n->type && isRecordType(n->type->pointee))
      escape(p.state, v);
    out.push_back({std::move(p.state), v});
  }
  cap(out);
  return out;
}

Outs Engine::evalDelete(State st, const ir::Node* n) {
  Outs values = evalAll(std::move(st), n->kids);
  const ir::Node* operand = n->kids.empty() ? nullptr : n->kids.front();
  const ir::Type* t = typeOf(operand);
  const bool record = t && isRecordType(t->pointee);
  const bool destructs = options_.program && record && !n->isArrayForm;
  const auto done = [&](State&& s, const Value& v, Outs& to, bool destroyed) {
    if (record && !destroyed) {
      // What the destructor releases or keeps is unknown.
      if (options_.program && nullness(s, v) != Nullness::Null) {
        if (const RegionId object = targetOf(v))
          escapeContents(s, object);
      }
    }
    release(s, v, n->isArrayForm ? Family::NewArray : Family::New, n, operand);
    if (record && !destroyed)
      clobber(s); // the destructor runs
    to.push_back({std::move(s), Value{}});
  };
  Outs out;
  for (Out& o : values) {
    const Value v = o.value;
    RegionId self = destructs && nullness(o.state, v) != Nullness::Null ? targetOf(v) : 0;
    const ir::Node* dtor = nullptr;
    if (self) {
      const std::string made = dynamicType(self);
      dtor = made.empty() ? options_.program->destructorOf(t->pointee)
                          : options_.program->destructorOf(made, true);
      self = dtor ? self : 0;
    }
    const Object* object = self ? o.state.objects.find(u_.rootOf(self)) : nullptr;
    // Deleting twice is reported at the release, not inside the destructor.
    if (self && !(object && object->status == Object::Status::Freed)) {
      if (auto ran = exploreCall(o.state, n, *dtor, {}, {}, self)) {
        for (Out& r : *ran)
          done(std::move(r.state), v, out, true);
        continue;
      }
    }
    done(std::move(o.state), v, out, false);
  }
  cap(out);
  return out;
}

// ---------------------------------------------------------------------------
// Conditions
// ---------------------------------------------------------------------------

Conds Engine::branchValue(State st, const Value& v, const ir::Node* n, const ir::Node* stmt) {
  Conds out;
  const auto take = [&](State&& s, bool truth) {
    PathEvent e;
    e.kind = PathEvent::Kind::Branch;
    e.node = n;
    e.stmt = stmt;
    e.taken = truth;
    declRefs(n, e.sources);
    e.text = exprText(n);
    record(s, std::move(e));
    out.push_back({std::move(s), truth});
  };
  confirm(st, v);
  if (const auto known = decideTruth(st, v)) {
    take(std::move(st), *known);
    return out;
  }
  result_.forkedOnUnknown = true;
  State other = st;
  const bool canBeTrue = assumeTruth(st, v, true);
  const bool canBeFalse = assumeTruth(other, v, false);
  st.splits += canBeTrue && canBeFalse;
  other.splits += canBeTrue && canBeFalse;
  if (canBeTrue)
    take(std::move(st), true);
  if (canBeFalse)
    take(std::move(other), false);
  return out;
}

namespace {

/// For `x > 0 || x == 0`, written where `x >= 0` would warn (-Wtype-limits),
/// the `x > 0`. As two paths the second one would look like a test for zero.
const ir::Node* notNegativeTest(const ir::Node& either) {
  const auto variable = [](const ir::Node* n, const char* op) {
    int decl = -1;
    if (n && n->kind == K::Binary && n->opSpelling == op && n->kids.size() == 2) {
      const ir::Node* x = strip(n->kids[0]);
      const ir::Node* zero = strip(n->kids[1]);
      if (x && x->kind == K::DeclRef && zero && zero->intValue && *zero->intValue == 0)
        decl = x->declId;
    }
    return decl;
  };
  const ir::Node* above = strip(either.kids[0]);
  const int decl = variable(above, ">");
  return decl >= 0 && variable(strip(either.kids[1]), "==") == decl ? above : nullptr;
}

} // namespace

Conds Engine::condition(State st, const ir::Node* n, const ir::Node* stmt) {
  Conds out;
  const ir::Node* s = strip(n);
  if (s && s->kind == K::Unary && s->opSpelling == "!" && !s->kids.empty()) {
    out = condition(std::move(st), s->kids.front(), stmt);
    for (CondOut& c : out)
      c.truth = !c.truth;
    return out;
  }
  if (s && s->kind == K::Binary && s->kids.size() >= 2) {
    const std::string& op = s->opSpelling;
    if (const ir::Node* above = op == "||" ? notNegativeTest(*s) : nullptr) {
      for (Out& l : eval(std::move(st), above->kids[0]))
        for (Out& zero : eval(std::move(l.state), above->kids[1]))
          append(out, branchCompare(std::move(zero.state), ">=", l.value, zero.value, above, stmt));
      cap(out);
      return out;
    }
    if (op == "&&" || op == "||") {
      const bool decisive = op == "||"; // the left value that ends it
      for (CondOut& l : condition(std::move(st), s->kids[0], s)) {
        if (l.truth == decisive)
          out.push_back(std::move(l));
        else
          append(out, condition(std::move(l.state), s->kids[1], s));
      }
      cap(out);
      return out;
    }
    if (op == ",") {
      for (Out& l : eval(std::move(st), s->kids[0]))
        append(out, condition(std::move(l.state), s->kids[1], stmt));
      cap(out);
      return out;
    }
    if (isComparisonOp(op)) {
      for (Out& l : eval(std::move(st), s->kids[0])) {
        const Value a = l.value;
        for (Out& r : eval(std::move(l.state), s->kids[1])) {
          const ir::Node* loop = stmt && stmt == loop_ ? loop_ : nullptr;
          emit(r.state, &Hooks::onOperator, OperatorEvent{s, a, r.value, nullptr, loop});
          const Value x = isPointerValue(r.value) ? asPointer(a, s->kids[0]) : a;
          const Value y = isPointerValue(a) ? asPointer(r.value, s->kids[1]) : r.value;
          const bool macro = fromMacro(s);
          const State before = macro ? r.state : State{};
          Conds compared = branchCompare(std::move(r.state), op, x, y, s, stmt);
          if (macro)
            onlyAssumed(compared, before);
          if (op == "==" || op == "!=")
            noteMapFailed(compared, op == "==", s, a, r.value);
          append(out, std::move(compared));
        }
      }
      cap(out);
      return out;
    }
  }
  if (s && s->kind == K::Conditional && s->kids.size() >= 3) {
    for (CondOut& c : condition(std::move(st), s->kids[0], s))
      append(out, condition(std::move(c.state), s->kids[c.truth ? 1 : 2], stmt));
    cap(out);
    return out;
  }
  if (s && s->kind == K::Var) {
    // `if (T x = init)`: the declaration ran already.
    Place p{u_.region(RegionKind::Local, 0, s->declId), s->type, s->declId, s->name, {s->declId}};
    const Value v = load(st, p, s);
    return branchValue(std::move(st), v, s, stmt);
  }
  for (Out& o : eval(std::move(st), n)) {
    Conds tested = branchValue(std::move(o.state), o.value, s ? s : n, stmt);
    vouch(tested, o.value, s);
    append(out, std::move(tested));
  }
  cap(out);
  return out;
}

/// Where a predicate nothing is known of said yes about a pointer, the pointer
/// was as it should be.
void Engine::vouch(Conds& outs, const Value& result, const ir::Node* call) const {
  if (!call || call->kind != K::Call || !result.isSym())
    return;
  const SymInfo& info = u_.sym(result.id);
  if (info.source != call || findModel(info.op))
    return;
  for (const Value& a : info.args) {
    if (!a.isSym() || !u_.sym(a.id).pointer)
      continue;
    const SymId origin = u_.sym(a.id).origin;
    for (CondOut& c : outs) {
      if (!c.truth)
        continue;
      // A null found earlier is not shown where the predicate accepts it.
      if (nullness(c.state, a) == Nullness::Null)
        c.state.facts[a.id].assumed = true;
      c.state.facts[a.id].vouched = true;
      if (origin)
        c.state.facts[origin].vouched = true;
    }
  }
}

/// `p == MAP_FAILED`: there is no mapping to release.
void Engine::noteMapFailed(Conds& outs, bool equal, const ir::Node* n, const Value& a,
                           const Value& b) {
  const auto minusOne = [](const ir::Node* e) {
    e = strip(e);
    while (e && e->kind == K::Cast && !e->kids.empty())
      e = strip(e->kids.back());
    if (!e || e->kind != K::Unary || e->opSpelling != "-" || e->kids.empty())
      return false;
    const ir::Node* one = strip(e->kids.front());
    return one && one->intValue && *one->intValue == 1;
  };
  for (int side = 0; side < 2; ++side) {
    const Value& v = side ? b : a;
    if (!v.isSym() || !minusOne(n->kids[side ? 0 : 1]))
      continue;
    const RegionId region = u_.sym(v.id).region;
    for (CondOut& c : outs) {
      Object* o = region ? c.state.objects.find(region) : nullptr;
      if (o && o->family == Family::Mapping && c.truth == equal)
        o->status = Object::Status::None;
    }
  }
}

Conds Engine::branchCompare(State st, const std::string& op, const Value& a, const Value& b,
                            const ir::Node* n, const ir::Node* stmt) {
  Conds out;
  const auto take = [&](State&& s, bool truth) {
    PathEvent e;
    e.kind = PathEvent::Kind::Branch;
    e.node = n;
    e.stmt = stmt;
    e.taken = truth;
    declRefs(n, e.sources);
    e.text = exprText(n);
    record(s, std::move(e));
    out.push_back({std::move(s), truth});
  };
  const auto constant = [](const Value& v) {
    return v.kind == Value::Kind::Int || v.kind == Value::Kind::Null;
  };
  if (constant(b))
    confirm(st, a);
  if (constant(a))
    confirm(st, b);
  // `i <= n` with a counter at 0 is no check that leaves `n` zero.
  std::vector<SymId> unchecked;
  const auto spelled = [](const ir::Node* e) {
    const ir::Node* s = strip(e);
    return s && (s->intValue || s->kind == K::SizeOf);
  };
  if (loop_ && stmt == loop_ && n->kids.size() == 2 && !spelled(n->kids[0]) &&
      !spelled(n->kids[1])) {
    for (const Value& v : {a, b}) {
      const Facts* f = v.isSym() ? st.facts.find(v.id) : nullptr;
      if (v.isSym() && !(f && f->zeroAdmitted))
        unchecked.push_back(v.id);
    }
  }
  State whenTrue = st, whenFalse = std::move(st);
  const bool canBeTrue = assume(whenTrue, op, a, b, true);
  const bool canBeFalse = assume(whenFalse, op, a, b, false);
  if (canBeTrue && canBeFalse) {
    result_.forkedOnUnknown = true;
    ++whenTrue.splits;
    ++whenFalse.splits;
  }
  if (canBeTrue)
    take(std::move(whenTrue), true);
  if (canBeFalse)
    take(std::move(whenFalse), false);
  for (const SymId s : unchecked) {
    for (CondOut& c : out) {
      if (Facts* f = c.state.facts.find(s))
        f->zeroAdmitted = false;
    }
  }
  return out;
}

} // namespace kagami::engine
