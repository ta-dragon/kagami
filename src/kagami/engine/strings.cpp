// src/kagami/engine/strings.cpp — what writes, copies and library calls say
// about the terminator of a string (T-90).

#include "engine/buffers.h"
#include "engine/engine_impl.h"

#include <algorithm>

namespace kagami::engine {

using midend::IntType;

namespace {

/// `size_t`, for the arithmetic on string lengths.
const ir::Type* sizeType() {
  static const ir::Type type = [] {
    ir::Type t;
    t.kind = t.canonicalKind = ir::Type::Kind::ULong;
    t.sizeBytes = 8;
    t.bitWidth = 64;
    return t;
  }();
  return &type;
}

} // namespace

bool isCharacter(const ir::Type* t) {
  if (!t || !t->sizeBytes)
    return false;
  // In C, wchar_t is a typedef of an ordinary integer type.
  if (t->name == "wchar_t" || t->spelling == "wchar_t")
    return true;
  switch (t->canonicalKind) {
  case ir::Type::Kind::Char:
  case ir::Type::Kind::SChar:
  case ir::Type::Kind::UChar:
  case ir::Type::Kind::WChar:
  case ir::Type::Kind::Char16:
  case ir::Type::Kind::Char32:
    return true;
  default:
    return false;
  }
}

long long pointeeBytes(const ir::Node* expr) {
  while (expr && expr->kids.size() == 1 && !expr->type)
    expr = expr->kids.front();
  const ir::Type* t = expr ? expr->type : nullptr;
  const ir::Type* to = !t ? nullptr : t->pointee ? t->pointee : t->elementType;
  if (!to)
    return 0;
  return to->canonicalKind == ir::Type::Kind::Void ? 1 : to->sizeBytes;
}

const Context& Engine::query(const State& st) {
  context_.state_ = &st;
  context_.checker_ = 0;
  return context_;
}

Engine::StringTarget Engine::stringTarget(const State& st, const Place& p) const {
  StringTarget out;
  if (!p.region)
    return out;
  const Region r = u_.get(p.region);
  if (r.kind == RegionKind::Element) {
    out.object = r.parent;
    out.index = r.index;
  } else {
    out.object = p.region;
    // Only what a pointer reaches can be the start of a string.
    out.scalar = r.kind != RegionKind::Heap && r.kind != RegionKind::Pointee;
  }
  if (const StringFact* f = st.strings.find(out.object))
    out.before = *f;
  return out;
}

void Engine::noteStore(State& st, const StringTarget& target, const Place& p, const Value& v) {
  if (!target.object)
    return;
  if (!isCharacter(p.type) || target.index < 0 || (target.scalar && !target.before)) {
    if (target.before)
      st.strings.erase(target.object);
    return;
  }
  const long long width = p.type->sizeBytes, at = target.index;
  const bool constant = v.kind == Value::Kind::Int;
  StringFact f;
  f.width = width;
  if (target.before)
    f = *target.before;
  f.length = Value{};
  if (constant && v.bits == 0) {
    if (f.width == 0) {
      st.strings[target.object] = f; // still all zero
      return;
    }
    if (f.width != width)
      f = StringFact{width};
    f.end = f.end ? std::min(*f.end, at) : at;
    f.nonzero = std::min(f.nonzero, at);
    f.limit = false;
    f.restUnset = false;
  } else if (!target.before) {
    return;
  } else {
    if (f.width == 0) { // a character in a zeroed block
      f = StringFact{width};
      f.end = at ? 0 : 1;
      f.nonzero = at == 0 && constant ? 1 : 0;
    } else if (f.width != width) {
      st.strings.erase(target.object);
      return;
    } else if (constant) {
      if (at == f.nonzero) {
        ++f.nonzero;
        if (f.end && *f.end == at)
          f.end.reset();
      } else if (at > f.nonzero) {
        f.restUnset = false;
        if (f.end && *f.end == at)
          f.end.reset();
      }
    } else {
      f.nonzero = std::min(f.nonzero, at);
      if (f.end && *f.end == at)
        f.end.reset();
      f.restUnset = false;
    }
  }
  st.strings[target.object] = f;
}

void Engine::forgetStrings(State& st, RegionId region) {
  st.strings.eraseIf([&](const auto& item) { return u_.within(item.first, region); });
}

std::optional<Engine::StringEffect> Engine::stringEffect(State& st, const std::string& name,
                                                         const ir::Node* call,
                                                         const std::vector<Value>& args) {
  const TransferModel* t = findTransfer(name);
  if (!t || t->dst < 0 || static_cast<size_t>(t->dst) >= args.size())
    return std::nullopt;
  const auto argument = [&](int i) -> const ir::Node* {
    return i >= 0 && static_cast<size_t>(i + 1) < call->kids.size() ? call->kids[i + 1] : nullptr;
  };
  const auto has = [&](int i) { return i >= 0 && static_cast<size_t>(i) < args.size(); };
  if (!isPointerValue(args[t->dst]) || nullness(st, args[t->dst]) == Nullness::Null)
    return std::nullopt;
  targetOf(args[t->dst]); // the object a parameter points to
  if (has(t->src) && isPointerValue(args[t->src]) && t->op != Transfer::Fill)
    targetOf(args[t->src]);

  const long long stride = pointeeBytes(argument(t->dst));
  const bool wideStride = stride == 2 || stride == 4;
  const long long width = t->wide || (t->op == Transfer::Copy && wideStride) ? stride : 1;
  const Context& context = query(st);
  const auto m = memoryAt(context, args[t->dst], stride);
  if (!m || !m->object || width <= 0)
    return std::nullopt;
  StringEffect effect{m->object, std::nullopt};
  if (!m->offset.exact() || *m->offset.lo < 0 || *m->offset.lo % width)
    return effect;
  const long long k = *m->offset.lo / width;

  std::optional<StringFact> old;
  if (const StringFact* f = st.strings.find(m->object); f && (f->width == width || !f->width))
    old = *f;
  if (old && old->width && old->end && *old->end < k) {
    effect.fact = old; // written after the terminator
    return effect;
  }
  const long long head = !old ? 0 : old->width ? old->nonzero : k;
  if (k > head)
    return effect;
  const bool unset = old ? old->restUnset : contains(st.uninit, m->object);

  StringFact f;
  f.width = width;
  const auto count = [&]() -> Bounds {
    return has(t->count) ? boundsOf(context, args[t->count]) : Bounds{};
  };
  const auto source = [&](int i) {
    Length none;
    none.chars.lo = 0;
    if (!has(i))
      return none;
    const auto from = memoryAt(context, args[i], pointeeBytes(argument(i)));
    return from ? lengthAt(context, *from, width) : none;
  };
  const auto atLeast = [](const Bounds& b) { return std::max(0LL, b.lo.value_or(0)); };
  /// `n` characters that are not NUL were written at `k`; no terminator.
  const auto filled = [&](long long n, bool exact) {
    f.nonzero = std::max(head, k + n);
    if (old && old->width && old->end && exact && *old->end >= k + n)
      f.end = old->end;
    f.restUnset = unset && exact && k + n >= head;
  };
  /// A string of `chars` characters and its terminator were written at `at`.
  const auto terminated = [&](long long at, const Bounds& chars) {
    f.nonzero = std::max(0LL, at) + atLeast(chars);
    if (chars.hi)
      f.end = at + *chars.hi;
  };

  switch (t->op) {
  case Transfer::Fill: {
    const Bounds n = count();
    const long long unit = t->wide ? 1 : width; // bytes per character in `count`
    const bool zero =
        !has(t->src) || (args[t->src].kind == Value::Kind::Int && args[t->src].bits == 0);
    const bool nonzero =
        has(t->src) && args[t->src].kind == Value::Kind::Int && args[t->src].bits != 0;
    if (zero && atLeast(n) / unit >= 1) {
      f.end = k;
      f.nonzero = std::min(head, k);
    } else if (nonzero && atLeast(n) / unit >= 1) {
      filled(atLeast(n) / unit, n.exact());
    } else {
      return effect;
    }
    break;
  }
  case Transfer::Copy: {
    const Bounds bytes = count();
    const long long unit = t->wide ? 1 : width;
    if (!bytes.exact())
      return effect;
    const long long n = *bytes.lo / unit;
    const Length s = source(t->src);
    if (n <= 0) {
      effect.fact = old;
      return effect;
    }
    if (*s.chars.lo >= n) {
      filled(n, true);
    } else if (s.exact && s.exact->isConstant()) {
      terminated(k, {s.exact->add, s.exact->add});
    } else {
      return effect;
    }
    break;
  }
  case Transfer::StrCopy: {
    const Length s = source(t->src);
    if (s.unterminated)
      return effect;
    terminated(k, s.chars);
    if (k == 0)
      f.length = s.symbol;
    break;
  }
  case Transfer::StrNCopy: {
    const Bounds n = count();
    const Length s = source(t->src);
    if (!n.exact() || *n.lo <= 0)
      return effect;
    if (s.chars.hi && *s.chars.hi < *n.lo)
      terminated(k, s.chars);
    else if (*s.chars.lo >= *n.lo)
      filled(*n.lo, true);
    else
      f.nonzero = k + std::min(*s.chars.lo, *n.lo);
    break;
  }
  case Transfer::StrCat:
  case Transfer::StrNCat: {
    const Length d = lengthAt(context, *m, width);
    Length s = source(t->src);
    if (d.unterminated)
      return effect;
    Bounds added = s.chars;
    if (t->op == Transfer::StrNCat) {
      const Bounds n = count();
      added.lo = std::min(atLeast(added), atLeast(n));
      if (n.hi)
        added.hi = added.hi ? std::min(*added.hi, *n.hi) : *n.hi;
    }
    const bool fixed = d.chars.exact();
    f.nonzero = k + atLeast(d.chars) + (fixed ? atLeast(added) : 0);
    if (d.chars.hi && added.hi)
      f.end = k + *d.chars.hi + *added.hi;
    break;
  }
  case Transfer::Format: {
    const auto out = formatted(context, args, static_cast<size_t>(t->src));
    if (!out)
      return effect;
    terminated(k, out->chars);
    break;
  }
  case Transfer::FormatN:
  case Transfer::StrLCopy: {
    const Bounds n = count();
    if (!n.hi)
      return effect;
    if (*n.hi <= 0) {
      effect.fact = old;
      return effect;
    }
    Bounds chars{0, std::nullopt};
    if (t->op == Transfer::StrLCopy)
      chars = source(t->src).chars;
    else if (has(t->src))
      if (const auto out = formatted(context, args, static_cast<size_t>(t->src)))
        chars = out->chars;
    f.nonzero = k + std::min(atLeast(chars), std::max(0LL, atLeast(n) - 1));
    f.end = k + (chars.hi ? std::min(*chars.hi, *n.hi - 1) : *n.hi - 1);
    f.limit = !chars.hi;
    break;
  }
  case Transfer::Line: {
    const Bounds n = count();
    if (!n.hi || *n.hi <= 0)
      return effect;
    f.nonzero = k;
    f.end = k + *n.hi - 1;
    f.limit = true;
    break;
  }
  default:
    return effect;
  }
  effect.fact = f;
  return effect;
}

void Engine::apply(State& st, const std::optional<StringEffect>& effect) {
  if (!effect)
    return;
  if (effect->fact)
    st.strings[effect->object] = *effect->fact;
  else
    st.strings.erase(effect->object);
}

Value Engine::stringLength(State& st, const ir::Node* call, const ir::Node* argument,
                           const Value& pointer, long long width) {
  RegionId object = 0;
  Bounds chars{0, std::nullopt};
  bool start = false;
  if (isPointerValue(pointer) && nullness(st, pointer) != Nullness::Null) {
    targetOf(pointer);
    const Context& context = query(st);
    if (const auto m = memoryAt(context, pointer, pointeeBytes(argument))) {
      const Length l = lengthAt(context, *m, width);
      if (l.exact && l.exact->isConstant())
        return Value::integer(l.exact->add, IntType{64, false, false});
      if (l.symbol.isSym() && l.symbol.id)
        return l.symbol;
      if (!l.unterminated)
        chars = l.chars;
      object = m->object;
      start = m->offset.exact() && *m->offset.lo == 0 && !l.unterminated;
    }
  }
  const Value out = fresh("strlen", call && call->type ? call->type : sizeType());
  SymInfo& info = u_.sym(out.id);
  info.source = call;
  info.origin = out.id;
  info.args = {pointer}; // what was measured
  const long long lo = std::max(0LL, chars.lo.value_or(0));
  if (info.type && (lo > 0 || chars.hi)) {
    const midend::IntRange type = midend::typeRange(*info.type);
    Facts& facts = st.facts[out.id];
    facts.range = midend::IntRange{true, lo, chars.hi.value_or(type.hi)};
    facts.openHigh = !chars.hi;
  }
  if (start && object && !u_.literal(object)) {
    StringFact* f = st.strings.find(object);
    if (!f) {
      f = &st.strings[object];
      f->width = width;
      f->nonzero = lo;
      f->end = chars.hi;
    }
    if (f->width == width)
      f->length = out;
  }
  return out;
}

void Engine::noteDuplicate(State& st, const Value& block, const ir::Node* argument,
                           const Value& source, long long width) {
  if (!block.isSym() || !u_.sym(block.id).region || width <= 0)
    return;
  const RegionId region = u_.sym(block.id).region;
  const Value length = stringLength(st, nullptr, argument, source, width);
  const Value count =
      arithmetic(st, "+", length, Value::integer(1, IntType{64, false, false}), sizeType());
  noteSize(st, block, count, Value::integer(width, IntType{64, false, false}));
  const Context& context = query(st);
  const auto m = memoryAt(context, source, width);
  if (!m)
    return;
  const Length l = lengthAt(context, *m, width);
  StringFact f;
  f.width = width;
  f.nonzero = std::max(0LL, l.chars.lo.value_or(0));
  f.end = l.chars.hi;
  f.length = length;
  st.strings[region] = f;
}

} // namespace kagami::engine
