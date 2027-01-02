// src/kagami/engine/semantics.cpp — values, facts and memory of one path.

#include "engine/bounds.h"
#include "engine/buffers.h"
#include "engine/engine_impl.h"
#include "engine/wrappers.h"

#include <climits>

namespace kagami::engine {

using midend::IntRange;
using midend::IntType;
using midend::TypedRange;

// ---------------------------------------------------------------------------
// Universe
// ---------------------------------------------------------------------------

Universe::Universe() {
  regions_.push_back({}); // 0: unknown
  syms_.push_back({});    // 0: unused
}

RegionId Universe::region(RegionKind kind, RegionId parent, int key, long long index) {
  const auto id = static_cast<RegionId>(regions_.size());
  const auto [it, added] =
      regionIds_.emplace(std::make_tuple(static_cast<int>(kind), parent, key, index), id);
  if (!added)
    return it->second;
  Region r;
  r.kind = kind;
  r.parent = parent;
  r.root = parent ? regions_[parent].root : id;
  r.key = key;
  r.index = index;
  r.weak = (kind == RegionKind::Element && index < 0) || (parent && regions_[parent].weak);
  regions_.push_back(r);
  return id;
}

bool Universe::within(RegionId r, RegionId ancestor) const {
  for (; r; r = regions_[r].parent) {
    if (r == ancestor)
      return true;
  }
  return false;
}

SymId Universe::newSym(SymInfo info) {
  syms_.push_back(std::move(info));
  return static_cast<SymId>(syms_.size() - 1);
}

SymId Universe::intern(const std::string& op, const std::vector<Value>& args,
                       std::optional<IntType> type) {
  std::string key = op;
  for (const Value& v : args) {
    key += '|';
    key += std::to_string(static_cast<int>(v.kind)) + ":" + std::to_string(v.id) + ":" +
           std::to_string(v.bits);
  }
  if (type)
    key += "#" + std::to_string(type->width) + (type->isSigned ? "s" : "u");
  const auto it = interned_.find(key);
  if (it != interned_.end())
    return it->second;
  SymInfo info;
  info.op = op;
  info.args = args;
  info.type = type;
  info.interned = true;
  const SymId s = newSym(std::move(info));
  interned_[key] = s;
  return s;
}

RegionId Universe::pointeeOf(SymId s) {
  if (!syms_[s].region)
    syms_[s].region = region(RegionKind::Pointee, 0, static_cast<int>(s));
  return syms_[s].region;
}

// ---------------------------------------------------------------------------
// Reading values
// ---------------------------------------------------------------------------

Value Engine::fresh(const std::string& name, const ir::Type* type) {
  SymInfo info;
  info.op = name;
  info.type = midend::intTypeOf(type);
  info.pointer = isPointerType(type);
  return Value::sym(u_.newSym(std::move(info)));
}

bool Engine::isPointerValue(const Value& v) const {
  return v.kind == Value::Kind::Null || v.kind == Value::Kind::Addr ||
         (v.isSym() && u_.sym(v.id).pointer);
}

std::optional<IntType> Engine::intTypeOfValue(const Value& v) const {
  if (v.kind == Value::Kind::Int)
    return v.type;
  if (v.isSym())
    return u_.sym(v.id).type;
  return std::nullopt;
}

Nullness Engine::nullness(const State& st, const Value& v) const {
  switch (v.kind) {
  case Value::Kind::Null:
    return Nullness::Null;
  case Value::Kind::Addr:
    return Nullness::NonNull;
  case Value::Kind::Int:
    return v.bits == 0 ? Nullness::Null : Nullness::NonNull;
  case Value::Kind::Sym:
    if (const Facts* f = st.facts.find(v.id)) {
      if (f->nullness != Nullness::Unknown)
        return f->nullness;
      if (f->range && f->range->lo == 0 && f->range->hi == 0)
        return Nullness::Null;
      if (f->range && !f->range->contains(0))
        return Nullness::NonNull;
      if (contains(f->excluded, 0LL))
        return Nullness::NonNull;
    }
    return Nullness::Unknown;
  default:
    return Nullness::Unknown;
  }
}

/// A range this path established, as opposed to the range of the type.
std::optional<IntRange> Engine::knownRange(const State& st, const Value& v) const {
  if (v.kind == Value::Kind::Int) {
    if (!v.type.isSigned && v.type.width >= 64 && v.bits < 0)
      return std::nullopt; // above LLONG_MAX
    return midend::rangeOf(v.bits);
  }
  if (v.isSym()) {
    if (const Facts* f = st.facts.find(v.id))
      return f->range;
  }
  return std::nullopt;
}

std::optional<IntRange> Engine::range(const State& st, const Value& v) const {
  if (auto r = knownRange(st, v))
    return r;
  if (v.isSym() && u_.sym(v.id).type) {
    IntRange r = midend::typeRange(*u_.sym(v.id).type);
    if (const Facts* f = st.facts.find(v.id)) {
      for (bool again = true; again && r.lo < r.hi;) {
        again = false;
        if (contains(f->excluded, r.lo)) {
          ++r.lo;
          again = true;
        }
        if (contains(f->excluded, r.hi)) {
          --r.hi;
          again = true;
        }
      }
    }
    return r;
  }
  return std::nullopt;
}

RegionId Engine::targetOf(const Value& v) {
  if (v.kind == Value::Kind::Addr)
    return v.id;
  if (v.isSym())
    return u_.pointeeOf(v.id);
  return 0;
}

// ---------------------------------------------------------------------------
// Conversions and arithmetic
// ---------------------------------------------------------------------------

Value Engine::convert(State& st, Value v, const ir::Type* type) {
  if (!type)
    return v;
  if (isPointerType(type)) {
    if (v.kind == Value::Kind::Int)
      return v.bits == 0 ? Value::null() : fresh("(int→pointer)", type);
    return v;
  }
  if (isFloatType(type)) {
    if (v.kind == Value::Kind::Sym) {
      const SymInfo& info = u_.sym(v.id);
      const bool zero = info.source && info.source->floatValue == 0.0;
      const auto taint = valueTaint(st, v);
      // A number that is followed keeps its identity between floating types.
      if (zero || (taint && !info.type))
        return v;
      const Value out = fresh("(double)", type);
      if (taint) {
        st.taint.values[out.id] = *taint;
        st.taint.values[out.id].alias = v.id;
      }
      return out;
    }
    return v.kind == Value::Kind::Int ? fresh("(double)", type) : v;
  }
  const auto t = midend::intTypeOf(type);
  if (!t)
    return v;
  if (v.kind == Value::Kind::Int) {
    if (t->isBool)
      return Value::integer(v.bits != 0, *t);
    return Value::integer(midend::normalizeInt(static_cast<std::uint64_t>(v.bits), *t), *t);
  }
  if (!v.isSym() || u_.sym(v.id).pointer)
    return v;
  const auto from = u_.sym(v.id).type;
  if (!from || *from == *t)
    return v;
  const auto r = range(st, v);
  // An unsigned 64-bit value with no upper limit may turn negative.
  const bool wraps = !from->isSigned && from->width >= 64 && t->isSigned && t->width >= 64 && r &&
                     r->hi == LLONG_MAX && r->lo != r->hi;
  if (r && !wraps && midend::fitsType(*r, *t))
    return v; // value preserved: keep the identity
  const Value out = Value::sym(u_.intern("cast" + std::to_string(t->width) +
                                             (t->isSigned ? "s" : "u") + (t->isBool ? "b" : ""),
                                         {v}, *t));
  // `int id = read_u32();` is negative for half of what can be read.
  // So is one read from input, however it got here.
  if (t->isSigned && !from->isSigned && from->width == t->width && t->width >= 16 &&
      !from->isBool) {
    const auto input = st.taint.values.empty() ? std::nullopt : valueTaint(st, v);
    // Unless the reader said how few bits it returns: those all stay positive.
    const Taint* own = st.taint.values.empty() ? nullptr : st.taint.values.find(v.id);
    const bool narrow = own && own->bits && own->bits < t->width;
    if (!narrow && (fromCall(v, 0) || (input && input->external() && !input->has(Taint::kHigh))))
      st.facts[out.id].wraps = true;
  }
  return out;
}

bool Engine::fromCall(const Value& v, int depth) const {
  if (!v.isSym() || depth > 4)
    return false;
  const SymInfo& info = u_.sym(v.id);
  if (info.source && info.source->kind == ir::Node::Kind::Call && !info.pointer) {
    // A length is not data, `rb16` or `r8` cannot read a large number, and
    // neither can `read_int(bs, 4)`.
    for (const char* narrow : {"len", "8", "16", "24"}) {
      if (info.op.find(narrow) != std::string::npos)
        return false;
    }
    const bool bits =
        info.op.find("int") != std::string::npos || info.op.find("bit") != std::string::npos;
    return !bits || std::none_of(info.args.begin(), info.args.end(), [](const Value& a) {
      return a.kind == Value::Kind::Int && a.bits > 0 && a.bits < 32;
    });
  }
  for (const Value& a : info.args) {
    if (fromCall(a, depth + 1))
      return true;
  }
  return false;
}

Value Engine::offsetPointer(State& st, const std::string& op, const Value& pointer,
                            const Value& amount, long long step) {
  if (amount.kind == Value::Kind::Int && amount.bits == 0)
    return pointer;
  SymInfo info;
  info.op = op;
  info.args = {pointer, amount};
  info.pointer = true;
  info.step = step;
  if (pointer.isSym())
    info.origin = u_.sym(pointer.id).origin;
  RegionId target = nullness(st, pointer) == Nullness::Null ? 0 : targetOf(pointer);
  if (target) {
    const Region r = u_.get(target);
    if (r.kind == RegionKind::Element && r.index >= 0 && amount.kind == Value::Kind::Int) {
      // Through a cast the elements have another size: keep the arithmetic.
      const long long size = u_.stride(r.parent);
      const long long at = r.index + (op == "+" ? amount.bits : -amount.bits);
      if (at >= 0 && (!size || !step || size == step))
        return Value::address(u_.region(RegionKind::Element, r.parent, 0, at));
    }
    info.region = u_.region(RegionKind::Element, r.root, 0, -1);
  }
  const bool nonNull = nullness(st, pointer) == Nullness::NonNull;
  const SymId s = u_.newSym(std::move(info));
  if (nonNull)
    st.facts[s].nullness = Nullness::NonNull;
  return Value::sym(s);
}

Value Engine::arithmetic(State& st, const std::string& op, const Value& a, const Value& b,
                         const ir::Type* type) {
  const bool additive = op == "+" || op == "-";
  if (additive && (isPointerType(type) || isArrayType(type))) {
    const Value& p = isPointerValue(a) ? a : b;
    const Value& n = isPointerValue(a) ? b : a;
    const ir::Type* to = type->pointee ? type->pointee : type->elementType;
    const long long step = !to ? 0
                           : to->canonicalKind == ir::Type::Kind::Void
                               ? 1
                               : static_cast<long long>(to->sizeBytes);
    return offsetPointer(st, op, p, n, step);
  }

  const auto t = midend::intTypeOf(type);
  const auto ta = intTypeOfValue(a), tb = intTypeOfValue(b);
  if (a.kind == Value::Kind::Int && b.kind == Value::Kind::Int) {
    const auto f = midend::foldBinary(op, a.bits, a.type, b.bits, b.type);
    if (f.value)
      return Value::integer(*f.value, f.type);
  }
  // x * 0 and x & 0 are 0 whatever x is, also when the path knows x is 0.
  const auto isZero = [&](const Value& v) {
    const auto r = knownRange(st, v);
    return r && r->lo == 0 && r->hi == 0;
  };
  if (t && (op == "*" || op == "&") && (isZero(a) || isZero(b)))
    return Value::integer(0, *t);
  // So is x - x (`s - from` before anything moved `s`).
  if (t && op == "-" && a.isSym() && sameValue(a, b))
    return Value::integer(0, *t);
  const Value out = Value::sym(u_.intern(op, {a, b}, t));
  // The same expression computed again is the same number: what the path has
  // tested of it since (`if (*s - '0' > 7)`) stays.
  const auto know = [&](const IntRange& r) {
    std::optional<IntRange>& have = st.facts[out.id].range;
    if (!have || have->lo < r.lo || have->hi > r.hi)
      have = r;
  };
  if (ta && tb) {
    std::optional<TypedRange> ra, rb;
    if (auto r = knownRange(st, a))
      ra = TypedRange{*ta, *r};
    if (auto r = knownRange(st, b))
      rb = TypedRange{*tb, *r};
    if (ra && rb) {
      const auto result = midend::binaryRange(op, ra, rb);
      if (result.value && !result.overflow) {
        know(result.value->range);
      } else if (additive && t && t->isSigned && t->width <= 32) {
        // Signed arithmetic does not wrap: `num - 1` of `num <= 0` stays
        // negative, so `j < num - 1` cannot let a counter from 0 in.
        const IntRange x = ra->range, y = rb->range;
        const long long lo = op == "+" ? x.lo + y.lo : x.lo - y.hi;
        const long long hi = op == "+" ? x.hi + y.hi : x.hi - y.lo;
        const long long min = -(1LL << (t->width - 1)), max = -(min + 1);
        if (lo <= max && hi >= min)
          know(IntRange{true, std::max(lo, min), std::min(hi, max)});
      } else if (op == "<<" && t && t->width <= 64 && ra->range.lo == ra->range.hi) {
        // `1 << (3 * level)`: a constant shifted by a count with known limits.
        const long long x = ra->range.lo, from = rb->range.lo, to = rb->range.hi;
        const unsigned bits = t->width - (t->isSigned ? 1 : 0);
        if (x > 0 && from >= 0 && to < std::min(bits, 63u) && x <= (LLONG_MAX >> to) &&
            (bits >= 63 || (x << to) < (1LL << bits)))
          know(IntRange{true, x << from, x << to});
      }
      // A mask that covers all of `x` leaves it: `(4 - a) & 3` of an `a` in 1..3.
      const auto covers = [](const IntRange& mask, const IntRange& x) {
        return mask.lo == mask.hi && mask.lo >= 0 && (mask.lo & (mask.lo + 1)) == 0 && x.lo >= 0 &&
               x.hi <= mask.lo;
      };
      if (op == "&" && covers(rb->range, ra->range))
        st.facts[out.id].range = ra->range;
      else if (op == "&" && covers(ra->range, rb->range))
        st.facts[out.id].range = rb->range;
      // What a callee's test says of an operand it says of the result too:
      // `level--` in a callee that found `level` to be 0.
      const auto told = [&](const Value& v) {
        const Facts* f = v.isSym() ? st.facts.find(v.id) : nullptr;
        return (f && f->assumed) || heard(st, v).has_value();
      };
      if (Facts* f = st.facts.find(out.id); f && (told(a) || told(b)))
        f->assumed = true;
    }
  }
  taintAssembled(st, op, a, b, out);
  return out;
}

// ---------------------------------------------------------------------------
// Comparisons
// ---------------------------------------------------------------------------

namespace {

struct Pair {
  IntRange a, b;
  bool aDirect = false, bDirect = false; ///< conversion did not change the value
};

CmpOp baseOp(const std::string& op) {
  if (op == "==" || op == "!=")
    return CmpOp::Eq;
  return op == "<" || op == ">" ? CmpOp::Lt : CmpOp::Le;
}

} // namespace

std::optional<bool> Engine::decide(const State& st, CmpOp op, const Value& a, const Value& b,
                                   int depth) const {
  if (a.kind == Value::Kind::Int && b.kind == Value::Kind::Int) {
    // Exact, also above LLONG_MAX where ranges cannot express the value.
    const char* spelled = op == CmpOp::Eq ? "==" : op == CmpOp::Lt ? "<" : "<=";
    const auto f = midend::foldBinary(spelled, a.bits, a.type, b.bits, b.type);
    if (f.value)
      return *f.value != 0;
  }
  if (a.kind == b.kind && a.id == b.id && a.bits == b.bits && a.kind != Value::Kind::Uninit &&
      a.kind != Value::Kind::Aggregate)
    return op != CmpOp::Lt;
  for (const Relation& r : st.relations) {
    if (r.op == static_cast<int>(op) && r.a.kind == a.kind && r.a.id == a.id &&
        r.a.bits == a.bits && r.b.kind == b.kind && r.b.id == b.id && r.b.bits == b.bits)
      return r.truth;
  }
  if (isPointerValue(a) || isPointerValue(b)) {
    if (op != CmpOp::Eq)
      return std::nullopt;
    // A fresh block is no variable and no literal.
    const auto block = [&](const Value& v) { return v.isSym() && u_.sym(v.id).op == "alloc"; };
    const auto storage = [&](const Value& v) {
      if (v.kind != Value::Kind::Addr)
        return false;
      const RegionKind k = u_.rootKind(v.id);
      return k == RegionKind::Local || k == RegionKind::Global || k == RegionKind::Literal;
    };
    if ((block(a) && storage(b)) || (block(b) && storage(a)))
      return false;
    const Nullness na = nullness(st, a), nb = nullness(st, b);
    // Two blocks that are both still allocated are not one block. Both may be
    // null, unless one is known not to be.
    const auto live = [&](const Value& v) {
      const Object* o = block(v) ? st.objects.find(u_.sym(v.id).region) : nullptr;
      return o && o->status == Object::Status::Allocated;
    };
    if (live(a) && live(b) && u_.sym(a.id).region != u_.sym(b.id).region &&
        (na == Nullness::NonNull || nb == Nullness::NonNull))
      return false;
    if (na == Nullness::Null && nb == Nullness::Null)
      return true;
    if ((na == Nullness::Null && nb == Nullness::NonNull) ||
        (nb == Nullness::Null && na == Nullness::NonNull))
      return false;
    if (a.kind == Value::Kind::Addr && b.kind == Value::Kind::Addr) {
      const auto named = [&](RegionId r) {
        const RegionKind k = u_.rootKind(r);
        return k == RegionKind::Local || k == RegionKind::Global || k == RegionKind::Heap;
      };
      if (named(a.id) && named(b.id) && u_.rootOf(a.id) != u_.rootOf(b.id))
        return false;
    }
    return std::nullopt;
  }
  const auto ta = intTypeOfValue(a), tb = intTypeOfValue(b);
  if (!ta || !tb)
    return std::nullopt;
  const IntType ct = midend::commonType(*ta, *tb);
  const auto ra = range(st, a), rb = range(st, b);
  if (!ra || !rb)
    return std::nullopt;
  const auto ca = midend::convertRange({*ta, *ra}, ct), cb = midend::convertRange({*tb, *rb}, ct);
  if (!ca || !cb)
    return std::nullopt;
  const IntRange x = ca->range, y = cb->range;
  // An unsigned 64-bit value can lie above what a range can say.
  const auto unbounded = [](const Value& v, IntType t, const IntRange& r) {
    return v.kind != Value::Kind::Int && !t.isSigned && t.width >= 64 && r.hi == LLONG_MAX;
  };
  const bool xAbove = unbounded(a, *ta, *ra), yAbove = unbounded(b, *tb, *rb);
  switch (op) {
  case CmpOp::Eq: {
    if ((!xAbove && x.hi < y.lo) || (!yAbove && y.hi < x.lo))
      return false;
    if (x.lo == x.hi && y.lo == y.hi && x.lo == y.lo)
      return true;
    const auto excluded = [&](const Value& v, const IntRange& other) {
      const Facts* f = v.isSym() ? st.facts.find(v.id) : nullptr;
      return f && other.lo == other.hi && contains(f->excluded, other.lo);
    };
    if (excluded(a, y) || excluded(b, x))
      return false;
    break;
  }
  case CmpOp::Lt:
    if (!xAbove && x.hi < y.lo)
      return true;
    if (!yAbove && x.lo >= y.hi)
      return false;
    break;
  case CmpOp::Le:
    if (!xAbove && x.hi <= y.lo)
      return true;
    if (!yAbove && x.lo > y.hi)
      return false;
    break;
  }
  return std::nullopt;
}

Value Engine::zeroFor(const Value& v) const {
  if (isPointerValue(v))
    return Value::null();
  return Value::integer(0, IntType{32, true, false});
}

std::optional<bool> Engine::decideTruth(const State& st, const Value& v, int depth) const {
  switch (v.kind) {
  case Value::Kind::Null:
    return false;
  case Value::Kind::Addr:
    return true;
  case Value::Kind::Int:
    return v.bits != 0;
  case Value::Kind::Sym:
    break;
  default:
    return std::nullopt;
  }
  const Nullness n = nullness(st, v);
  if (n != Nullness::Unknown)
    return n == Nullness::NonNull;
  const SymInfo& info = u_.sym(v.id);
  // A product computed before the path learned that a factor is 0.
  if (info.args.size() == 2 && (info.op == "*" || info.op == "&")) {
    for (const Value& factor : info.args) {
      const auto r = knownRange(st, factor);
      if (r && r->lo == 0 && r->hi == 0)
        return false;
    }
  }
  if (depth < 4 && info.args.size() == 1 && info.op == "!") {
    if (auto inner = decideTruth(st, info.args[0], depth + 1))
      return !*inner;
  }
  if (depth < 4 && info.args.size() == 2 && isComparisonOp(info.op)) {
    Value a = info.args[0], b = info.args[1];
    if (info.op == ">" || info.op == ">=")
      std::swap(a, b);
    if (auto r = decide(st, baseOp(info.op), a, b, depth + 1))
      return info.op == "!=" ? !*r : *r;
  }
  if (auto r = decide(st, CmpOp::Eq, v, zeroFor(v), depth + 1))
    return !*r;
  return std::nullopt;
}

bool Engine::setNull(State& st, const Value& v) {
  if (!v.isSym())
    return nullness(st, v) != Nullness::NonNull;
  if (nullness(st, v) == Nullness::NonNull)
    return false;
  Facts& f = st.facts[v.id];
  f.nullness = Nullness::Null;
  if (!u_.sym(v.id).pointer)
    f.range = midend::rangeOf(0);
  // A failed allocation never existed; a failed realloc leaves the old block.
  const SymInfo& info = u_.sym(v.id);
  if (info.op == "alloc" && info.region) {
    if (Object* o = st.objects.find(info.region))
      o->status = Object::Status::None;
  }
  if (const PendingRealloc* p = st.reallocs.find(v.id)) {
    st.objects[p->old] = p->before;
    if (p->overwrote)
      insertSorted(st.lost, std::make_pair(p->overwrote, p->old));
    st.reallocs.erase(v.id);
  }
  return true;
}

bool Engine::setNonNull(State& st, const Value& v) {
  if (!v.isSym())
    return nullness(st, v) != Nullness::Null;
  if (nullness(st, v) == Nullness::Null)
    return false;
  Facts& f = st.facts[v.id];
  f.nullness = Nullness::NonNull;
  if (!u_.sym(v.id).pointer)
    insertSorted(f.excluded, 0LL);
  st.reallocs.erase(v.id);
  return true;
}

/// True when the upper (or lower) limit of `v` is not something the path showed.
bool Engine::isOpen(const State& st, const Value& v, bool high) const {
  const auto openSide = [&](SymId s, bool side) {
    const Facts* f = st.facts.find(s);
    if (!f || !f->range || (side ? f->openHigh : f->openLow))
      return true;
    const auto& t = u_.sym(s).type;
    if (!t)
      return false;
    const IntRange type = midend::typeRange(*t);
    return side ? f->range->hi == type.hi : f->range->lo == type.lo;
  };
  if (!v.isSym())
    return v.kind != Value::Kind::Int;
  if (openSide(v.id, high))
    return true;
  // Operands count with both sides. Expressions share them: visit each once.
  std::unordered_set<SymId> seen;
  std::vector<SymId> todo{v.id};
  while (!todo.empty()) {
    const SymId s = todo.back();
    todo.pop_back();
    for (const Value& a : u_.sym(s).args) {
      if (!a.isSym() || !seen.insert(a.id).second)
        continue;
      if (openSide(a.id, false) || openSide(a.id, true))
        return true;
      todo.push_back(a.id);
    }
  }
  return false;
}

/// Narrow a symbol to [lo, hi]; false when nothing remains.
bool Engine::restrict(State& st, const Value& v, long long lo, long long hi, bool zeroCheck,
                      bool openLow, bool openHigh) {
  const auto current = range(st, v);
  if (!current)
    return true;
  IntRange r = *current;
  r.lo = std::max(r.lo, lo);
  r.hi = std::min(r.hi, hi);
  if (r.lo > r.hi)
    return false;
  if (!v.isSym())
    return true;
  Facts& f = st.facts[v.id];
  while (r.lo < r.hi && contains(f.excluded, r.lo))
    ++r.lo;
  while (r.lo < r.hi && contains(f.excluded, r.hi))
    --r.hi;
  if (r.lo == r.hi && contains(f.excluded, r.lo))
    return false;
  if (r.lo > current->lo)
    f.openLow = openLow;
  if (r.hi < current->hi)
    f.openHigh = openHigh;
  // A negative descriptor: the open failed, there is nothing to close. 0 to 2
  // are the standard streams: `if (fd > 2) close(fd)` leaves those open.
  if (r.hi <= 2 && u_.sym(v.id).op == "handle") {
    if (Object* o = st.objects.find(u_.sym(v.id).region))
      o->status = Object::Status::None;
  }
  if (!(r == *current) || f.range) {
    f.range = r;
    if (zeroCheck && r.contains(0) && !contains(f.excluded, 0LL))
      f.zeroAdmitted = true;
  }
  // `abs(x) < n` bounds x on both sides. (`f` may move from here on.)
  const SymInfo& info = u_.sym(v.id);
  if (r.hi < current->hi && r.hi >= 0 && info.args.size() == 1 && info.args[0].isSym() &&
      (info.op == "abs" || info.op == "labs" || info.op == "llabs")) {
    const Value of = info.args[0];
    return restrict(st, of, -r.hi, r.hi, false, openHigh, openHigh);
  }
  // `o + 3 <= n` bounds o, where the sum cannot have wrapped around.
  if (!info.pointer && info.type && (info.op == "+" || info.op == "-") && info.args.size() == 2 &&
      info.args[0].isSym() && info.args[1].kind == Value::Kind::Int &&
      (r.hi < current->hi || r.lo > current->lo)) {
    const Value of = info.args[0];
    const long long add = info.args[1].bits;
    const auto x = range(st, of);
    const IntRange type = midend::typeRange(*info.type);
    constexpr long long kFar = LLONG_MAX / 4;
    if (x && add >= 0 && add < kFar && x->lo > -kFar && x->hi < kFar) {
      const long long by = info.op == "+" ? add : -add;
      if (x->lo + by >= type.lo && x->hi + by <= type.hi)
        return restrict(st, of, r.lo > current->lo && r.lo < kFar ? r.lo - by : LLONG_MIN,
                        r.hi < current->hi && r.hi > -kFar ? r.hi - by : LLONG_MAX, false, openLow,
                        openHigh);
    }
  }
  return true;
}

bool Engine::exclude(State& st, const Value& v, long long c) {
  if (!v.isSym())
    return true;
  Facts& f = st.facts[v.id];
  insertSorted(f.excluded, c);
  if (!f.range)
    return true;
  IntRange r = *f.range;
  if (r.lo == r.hi && r.lo == c)
    return false;
  if (r.lo == c)
    ++r.lo;
  else if (r.hi == c)
    --r.hi;
  f.range = r;
  return true;
}

/// Record `a op b == truth` (decide() returned nothing).
bool Engine::assumeBase(State& st, CmpOp op, const Value& a, const Value& b, bool truth) {
  if (isPointerValue(a) || isPointerValue(b)) {
    if (op != CmpOp::Eq) {
      // `s > buf`. Not of `&p[0]` at an unknown place, which is one value
      // wherever `p` has moved to.
      const auto placed = [&](const Value& v) {
        return isPointerValue(v) && !(v.kind == Value::Kind::Addr && u_.get(v.id).weak);
      };
      if (placed(a) && placed(b))
        st.relations.push_back({static_cast<int>(op), a, b, truth});
      return true;
    }
    const Nullness na = nullness(st, a), nb = nullness(st, b);
    // `p == q` with `q` found null is no test of `p` against null.
    const auto matched = [&](const Value& v, const Value& other) {
      const bool unknown = v.isSym() && nullness(st, v) == Nullness::Unknown;
      if (!(truth ? setNull(st, v) : setNonNull(st, v)))
        return false;
      if (truth && unknown && other.isSym())
        st.facts[v.id].assumed = true;
      return true;
    };
    if (na == Nullness::Null)
      return matched(b, a);
    if (nb == Nullness::Null)
      return matched(a, b);
    if (truth && na == Nullness::NonNull && !setNonNull(st, b))
      return false;
    if (truth && nb == Nullness::NonNull && !setNonNull(st, a))
      return false;
    st.relations.push_back({static_cast<int>(op), a, b, truth});
    return true;
  }

  const auto ta = intTypeOfValue(a), tb = intTypeOfValue(b);
  const auto ra = range(st, a), rb = range(st, b);
  if (ta && tb && ra && rb) {
    const IntType ct = midend::commonType(*ta, *tb);
    const auto ca = midend::convertRange({*ta, *ra}, ct), cb = midend::convertRange({*tb, *rb}, ct);
    if (ca && cb) {
      const bool aDirect = a.isSym() && ca->range == *ra;
      const bool bDirect = b.isSym() && cb->range == *rb;
      const IntRange x = ca->range, y = cb->range;
      const auto nearZero = [](const IntRange& r) {
        return r.lo == r.hi && r.lo >= -1 && r.lo <= 1;
      };
      bool refined = false, ok = true;
      // Each new limit is only as good as the one of the other side it came from.
      const bool weak = unentered_ && !truth;
      const bool aLow = weak || isOpen(st, a, false), aHigh = weak || isOpen(st, a, true);
      const bool bLow = weak || isOpen(st, b, false), bHigh = weak || isOpen(st, b, true);
      const auto narrow = [&](const Value& v, long long lo, long long hi, bool zeroCheck,
                              bool openLow, bool openHigh) {
        refined = true;
        ok = ok&& restrict(st, v, lo, hi, zeroCheck, openLow, openHigh);
      };
      switch (op) {
      case CmpOp::Eq:
        if (truth) {
          if (aDirect)
            narrow(a, y.lo, y.hi, nearZero(y), bLow, bHigh);
          if (bDirect)
            narrow(b, x.lo, x.hi, nearZero(x), aLow, aHigh);
        } else {
          if (aDirect && y.lo == y.hi) {
            refined = true;
            ok = ok && exclude(st, a, y.lo);
          }
          if (bDirect && x.lo == x.hi) {
            refined = true;
            ok = ok && exclude(st, b, x.lo);
          }
        }
        break;
      case CmpOp::Lt:
      case CmpOp::Le: {
        const long long strict = (op == CmpOp::Lt) == truth ? 1 : 0;
        if (truth) { // a < b, a <= b
          if (aDirect && y.hi != LLONG_MIN)
            narrow(a, LLONG_MIN, y.hi - strict, nearZero(y), false, bHigh);
          if (bDirect && x.lo != LLONG_MAX)
            narrow(b, x.lo + strict, LLONG_MAX, nearZero(x), aLow, false);
        } else { // a >= b, a > b
          if (aDirect && y.lo != LLONG_MAX)
            narrow(a, y.lo + strict, LLONG_MAX, nearZero(y), bLow, false);
          if (bDirect && x.hi != LLONG_MIN)
            narrow(b, LLONG_MIN, x.hi - strict, nearZero(x), false, aHigh);
        }
        break;
      }
      }
      if (!ok)
        return false;
      const auto quotient = [&](const Value& v) { return v.isSym() && u_.sym(v.id).op == "/"; };
      if (refined && (a.kind == Value::Kind::Int || b.kind == Value::Kind::Int) && !quotient(a) &&
          !quotient(b))
        return true;
    }
  }
  st.relations.push_back({static_cast<int>(op), a, b, truth});
  return true;
}

bool Engine::assume(State& st, const std::string& op, const Value& a, const Value& b, bool truth) {
  Value x = a, y = b;
  if (op == ">" || op == ">=")
    std::swap(x, y);
  const CmpOp base = baseOp(op);
  const bool wanted = op == "!=" ? !truth : truth;
  if (auto known = decide(st, base, x, y))
    return *known == wanted;
  if (!assumeBase(st, base, x, y, wanted))
    return false;
  if (base == CmpOp::Eq && !wanted && y.kind == Value::Kind::Int && y.bits == 0 &&
      !notTerminator(st, x))
    return false;
  taintChecked(st, base, x, y, wanted);
  return true;
}

bool Engine::assumeTruth(State& st, const Value& v, bool truth) {
  if (auto known = decideTruth(st, v))
    return *known == truth;
  if (!v.isSym())
    return true;
  const SymInfo info = u_.sym(v.id);
  if (info.args.size() == 1 && info.op == "!")
    return assumeTruth(st, info.args[0], !truth) && (truth ? setNonNull(st, v) : setNull(st, v));
  if (info.args.size() == 2 && isComparisonOp(info.op)) {
    if (!assume(st, info.op, info.args[0], info.args[1], truth))
      return false;
    return truth ? setNonNull(st, v) : setNull(st, v);
  }
  if (!(truth ? setNonNull(st, v) : setNull(st, v)) || (truth && !notTerminator(st, v)))
    return false;
  taintChecked(st, CmpOp::Eq, v, zeroFor(v), !truth);
  return true;
}

/// A character that is not NUL does not stand where a NUL was written at the
/// start of its object: after `s[0] = 0`, `*(s + n - 1) != 0` means n != 1.
bool Engine::notTerminator(State& st, const Value& c) {
  if (!c.isSym() || st.strings.empty())
    return true;
  const auto type = u_.sym(c.id).type;
  if (!type || type->width != 8)
    return true;
  const auto through = readThrough_.find(c.id);
  if (through == readThrough_.end())
    return true;
  const auto m = memoryAt(query(st), Value::sym(through->second), 1);
  if (!m || !m->object || !m->at ||
      (!m->at->isConstant() && m->at->scale != 1 && m->at->scale != -1))
    return true;
  const StringFact* f = st.strings.find(m->object);
  if (!f || f->width != 1 || !f->end || *f->end != 0 || f->limit)
    return true;
  if (m->at->isConstant())
    return m->at->add != 0;
  // scale * sym + add != 0
  const Value unknown = Value::sym(m->at->sym);
  const long long only = -m->at->add * m->at->scale;
  const auto now = knownRange(st, unknown);
  if (now && now->lo == only && now->hi == only)
    return false;
  return exclude(st, unknown, only);
}

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

bool Engine::isPrivate(const State& st, RegionId region) const {
  const RegionKind k = u_.rootKind(region);
  return (k == RegionKind::Local || k == RegionKind::Heap) && !st.escaped(u_.rootOf(region));
}

void Engine::noteExtent(RegionId array, const ir::Type* type) {
  if (!array || !isArrayType(type) || !type->sizeBytes || !type->arraySize)
    return;
  // Somewhere in a heap block is one region for every type the block is cast to.
  const Region at = u_.get(array);
  if (at.kind == RegionKind::Element && at.index < 0 && u_.rootKind(array) == RegionKind::Heap)
    return;
  // `T tail[1]` at the end of a struct stands for a longer array.
  if (u_.get(array).kind == RegionKind::Field && *type->arraySize <= 1)
    return;
  const long long n = static_cast<long long>(*type->arraySize);
  if (n > 0)
    u_.setExtent(array, {type->sizeBytes, type->sizeBytes / n});
}

void Engine::noteSize(State& st, const Value& block, const Value& count, const Value& element) {
  if (block.isSym() && u_.sym(block.id).region) {
    if (Object* o = st.objects.find(u_.sym(block.id).region))
      o->size = {count, element};
  }
}

Value Engine::load(State& st, const Place& p, const ir::Node* at) {
  if (p.decl >= 0)
    eraseValue(st.fresh, p.decl);
  if (isArrayType(p.type)) {
    if (!p.region)
      return fresh(p.name, p.type);
    noteExtent(p.region, p.type);
    return Value::address(u_.region(RegionKind::Element, p.region, 0, 0));
  }
  if (!p.region)
    return fresh(p.name, p.type);
  if (options_.program && p.decl >= 0 && !locals_.count(p.decl) && !st.store.find(p.region)) {
    if (const ir::Node* var = options_.program->constantGlobal(p.decl)) {
      result_.contextual = result_.contextual || options_.program->borrowed(p.decl);
      result_.contextual = true;
      return constantValue(st, *var);
    }
  }
  if (isRecordType(p.type)) {
    Value v;
    v.kind = Value::Kind::Aggregate;
    v.id = p.region;
    return v;
  }
  // Which element is read at an unknown index is not known either.
  if (u_.get(p.region).weak) {
    const Region element = u_.get(p.region);
    const bool counts = options_.members && element.kind == RegionKind::Field &&
                        !isPointerType(p.type) && options_.members->counts(element.key);
    const Value v = counts ? countAt(st, p.region, p.name, p.refs, p.type) : fresh(p.name, p.type);
    taintRead(st, p.region, v, p.type);
    noteParsed(st, v, p.region, p.type, at);
    if (p.through)
      readThrough_[v.id] = p.through;
    if (options_.members && isPointerType(p.type))
      sizeMember(st, p, v);
    return v;
  }
  // A literal ends in NUL: `""[0]` ends the loop that stands on it.
  if (const Region at = u_.get(p.region); at.kind == RegionKind::Element && p.type &&
                                          p.type->sizeBytes == 1 && midend::intTypeOf(p.type)) {
    const ir::Node* literal = u_.literal(at.parent);
    const auto text = literal ? literalText(*literal) : std::nullopt;
    if (text && at.index == static_cast<long long>(text->size()))
      return Value::integer(0, *midend::intTypeOf(p.type));
  }
  if (const Value* v = st.store.find(p.region)) {
    if (v->kind != Value::Kind::Uninit)
      return isByteOfWider(*v, p.type) && !fitsByte(st, *v, p, at) ? byteOf(st, *v, p) : *v;
  } else if (!unwritten(st, p.region)) {
    const Value v = fresh(p.name, p.type);
    st.store[p.region] = v;
    // In a callee: what the memory held before the call, unless it is its own.
    const Region root = u_.get(u_.rootOf(p.region));
    if (frame_->depth > 0 && !(root.kind == RegionKind::Local && frame_->own->count(root.key)))
      inputs_[v.id] = frame_->depth;
    taintRead(st, p.region, v, p.type);
    noteParsed(st, v, p.region, p.type, at);
    if (options_.members && isPointerType(p.type))
      sizeMember(st, p, v);
    if (at && isPointerType(p.type))
      noteOptional(p, v, *at);
    return v;
  }
  // Reading a freed block is USE_AFTER_FREE, whatever it held.
  const Object* object = st.objects.find(u_.rootOf(p.region));
  // Past the end of the array it is an overflow, not an uninitialized read.
  const Region accessed = u_.get(p.region);
  const Extent* bounds =
      accessed.kind == RegionKind::Element ? u_.extent(accessed.parent) : nullptr;
  const bool outside =
      bounds && bounds->element > 0 && accessed.index >= bounds->bytes / bounds->element;
  if (!outside && (!object || object->status != Object::Status::Freed))
    emit(st, &Hooks::onUninitRead, UninitEvent{at, p.name, p.refs, p.type, p.region});
  std::string name = p.name;
  const Region r = u_.get(p.region);
  if (r.kind == RegionKind::Field) {
    // "(heap1.w)" reads better than the expression in the executor view.
    const auto object = tokens_.find(r.parent);
    const auto field = fields_.find(r.key);
    if (object != tokens_.end() && field != fields_.end())
      name = "(" + object->second + "." + field->second + ")";
  }
  const Value v = fresh(name, p.type);
  st.store[p.region] = v; // reported once per path
  taintRead(st, p.region, v, p.type);
  return v;
}

/// A callback the unit tests elsewhere and this function calls without a test
/// (T-111): it may be null, like a result nobody has looked at.
void Engine::noteOptional(const Place& p, const Value& v, const ir::Node& at) {
  const Region& r = u_.get(p.region);
  if (r.kind != RegionKind::Field || !p.type->pointee || !v.isSym() ||
      p.type->pointee->canonicalKind != ir::Type::Kind::Function)
    return;
  WrapperFacts* facts = wrapperFacts();
  if (!facts || !facts->optionalCallback(*frame_->fn, r.key))
    return;
  SymInfo& info = u_.sym(v.id);
  info.mayBeNull = true;
  info.origin = v.id;
  info.source = &at;
}

/// `((unsigned char*)&word)[0]`: the memory holds a wider number than is read.
bool Engine::isByteOfWider(const Value& v, const ir::Type* type) const {
  const auto read = midend::intTypeOf(type);
  const auto held = read && read->width == 8 && !read->isBool ? intTypeOfValue(v) : std::nullopt;
  return held && held->width > 8;
}

/// A member or variable declared as a byte which was given a number known to
/// fit: it holds that number, not a part of it.
bool Engine::fitsByte(const State& st, const Value& v, const Place& p, const ir::Node* at) const {
  // Named itself: `*(unsigned char*)&word` is one byte of a wider number.
  const ir::Node* n = strip(at);
  if (!n || (n->kind != ir::Node::Kind::DeclRef && n->kind != ir::Node::Kind::MemberRef))
    return false;
  const auto r = range(st, v);
  const auto t = midend::intTypeOf(p.type);
  return r && t && midend::fitsType(*r, *t);
}

/// One of its bytes: a number of its own, from the same place.
Value Engine::byteOf(State& st, const Value& whole, const Place& p) {
  const auto taint = valueTaint(st, whole);
  const Value v = fresh(p.name, p.type);
  if (taint) {
    Taint t = *taint;
    t.flags &= static_cast<std::uint16_t>(~(Taint::kChecks | Taint::kByte | Taint::kRandom));
    st.taint.values[v.id] = t;
  }
  return v;
}

bool Engine::unwritten(const State& st, RegionId region) const {
  for (RegionId r = region; r; r = u_.get(r).parent) {
    if (contains(st.uninit, r))
      return true;
    if (st.store.find(r)) // a value assigned to the whole
      return false;
  }
  return false;
}

void Engine::escapeRegion(State& st, RegionId region) { escapeAll(st, {}, {region}); }

void Engine::escapeContents(State& st, RegionId region) {
  Value copy;
  copy.kind = Value::Kind::Aggregate;
  copy.id = region;
  escapeAll(st, {copy}, {});
}

void Engine::escape(State& st, const Value& v) { escapeAll(st, {v}, {}); }

/// Everything reachable from `values` and `regions`. A record can hold a copy
/// of itself and operands are shared, so each is followed once.
void Engine::escapeAll(State& st, std::vector<Value> values, std::vector<RegionId> regions) {
  std::unordered_set<RegionId> copied;
  std::unordered_set<SymId> symbols;
  const auto contents = [&](RegionId region) {
    for (const auto& [r, v] : st.store) {
      if (u_.within(r, region))
        values.push_back(v);
    }
  };
  while (!values.empty() || !regions.empty()) {
    if (!regions.empty()) {
      const RegionId region = regions.back();
      regions.pop_back();
      if (!region)
        continue;
      const RegionId root = u_.rootOf(region);
      Object& o = st.objects[root];
      if (o.escaped)
        continue;
      o.escaped = true;
      std::erase_if(st.uninit, [&](RegionId r) { return u_.rootOf(r) == root; });
      contents(root);
      continue;
    }
    const Value v = values.back();
    values.pop_back();
    if (v.kind == Value::Kind::Addr) {
      regions.push_back(v.id);
    } else if (v.kind == Value::Kind::Aggregate) { // a copy: only what it points to is shared
      if (copied.insert(v.id).second)
        contents(v.id);
    } else if (v.kind == Value::Kind::Sym && symbols.insert(v.id).second) {
      const SymInfo& info = u_.sym(v.id);
      regions.push_back(info.region);
      values.insert(values.end(), info.args.begin(), info.args.end());
    }
  }
}

/// A static of this unit that code from outside has no way to write.
bool Engine::keptByOthers(RegionId region) const {
  const Region& root = u_.get(u_.rootOf(region));
  return options_.program && root.kind == RegionKind::Global &&
         options_.program->privateGlobal(root.key);
}

/// Unknown code ran or an unknown address was written.
void Engine::clobber(State& st, bool hidden) {
  countsChanged(st);
  const auto reached = [&](const auto& item) {
    if (isPrivate(st, item.first))
      return false;
    if (!hidden && keptByOthers(item.first)) {
      result_.contextual = true;
      return false;
    }
    return true;
  };
  st.store.eraseIf(reached);
  st.taint.text.eraseIf([&](const auto& item) {
    return item.first && u_.rootKind(item.first) == RegionKind::Global && reached(item);
  });
  st.strings.eraseIf(reached);
}

void Engine::havoc(State& st, RegionId region) {
  countsChanged(st);
  forgetStrings(st, region);
  st.store.eraseIf([&](const auto& item) { return u_.within(item.first, region); });
  std::erase_if(st.uninit,
                [&](RegionId r) { return u_.within(r, region) || u_.within(region, r); });
}

/// `region` is about to be written: only what is inside it changes.
void Engine::overwrite(State& st, RegionId region) {
  forgetStrings(st, region);
  st.store.eraseIf([&](const auto& item) { return u_.within(item.first, region); });
  std::erase_if(st.uninit, [&](RegionId r) { return u_.within(r, region); });
}

void Engine::store(State& st, const Place& p, Value v) {
  v = convert(st, v, p.type);
  if (!st.tested.empty()) {
    const Region r = p.region ? u_.get(p.region) : Region{};
    forgetOutcomes(st, p.decl, r.kind == RegionKind::Field ? r.key : -1);
  }
  if (!p.region) {
    escape(st, v);
    clobber(st);
    return;
  }
  const Region target = u_.get(p.region);
  // As below, a member is only written as that member, or with its record.
  const bool counts = options_.members &&
                      (v.kind == Value::Kind::Aggregate || p.unionMember ||
                       (target.kind == RegionKind::Field && options_.members->counts(target.key)));
  if (counts)
    countsChanged(st);
  if (isElementPlace(target)) {
    putElement(st, p.region, v);
    return;
  }
  // Taken before the write below forgets what the target held.
  std::vector<std::pair<std::vector<RegionId>, Taint>> notes;
  if (v.kind == Value::Kind::Aggregate && v.id != p.region)
    notes = memberTaint(st, v.id);
  taintWrite(st, p, v);
  const StringTarget text = stringTarget(st, p);
  if (p.unionMember)
    havoc(st, target.parent); // the other members share the bytes
  if (!isPrivate(st, p.region)) {
    escape(st, v);
    // A write through an unknown pointer or to a global may alias other
    // objects reachable from outside.
    if (target.kind != RegionKind::Local && u_.rootKind(p.region) != RegionKind::This) {
      st.store.eraseIf([&](const auto& item) {
        const Region& r = u_.get(item.first);
        if (item.first == p.region || r.root == target.root || isPrivate(st, item.first) ||
            keptByOthers(item.first))
          return false;
        if (target.kind == RegionKind::Field)
          return r.kind == RegionKind::Field && r.key == target.key;
        if (r.kind == RegionKind::Field)
          return false;
        return u_.rootKind(item.first) == RegionKind::Pointee ||
               u_.rootKind(p.region) == RegionKind::Pointee;
      });
      // Writing a variable by its name changes no other object's text.
      st.strings.eraseIf([&](const auto& item) {
        return u_.rootOf(item.first) != target.root && !isPrivate(st, item.first) &&
               (p.decl < 0 || u_.rootKind(item.first) == RegionKind::Pointee);
      });
    }
  }
  if (target.weak) {
    const long long writes = st.writes;
    havoc(st, target.parent);
    if (!counts)
      st.writes = writes;
    noteStore(st, text, p, v);
    escape(st, v); // the element keeps it; where is unknown
    return;
  }
  if (v.kind == Value::Kind::Aggregate) {
    if (v.id == p.region)
      return;
    std::vector<std::pair<std::vector<RegionId>, Value>> copy;
    for (const auto& [r, value] : st.store) {
      if (!u_.within(r, v.id))
        continue;
      std::vector<RegionId> path;
      for (RegionId x = r; x != v.id; x = u_.get(x).parent)
        path.push_back(x);
      copy.emplace_back(std::move(path), value);
    }
    const bool sourceUninit = unwritten(st, v.id);
    overwrite(st, p.region);
    const auto moved = [&](const std::vector<RegionId>& path) {
      RegionId to = p.region;
      for (auto it = path.rbegin(); it != path.rend(); ++it) {
        const Region step = u_.get(*it);
        to = u_.region(step.kind, to, step.key, step.index);
      }
      return to;
    };
    for (const auto& [path, value] : copy)
      st.store[moved(path)] = value;
    for (const auto& [path, taint] : notes)
      st.taint.text[moved(path)] = taint;
    if (sourceUninit)
      insertSorted(st.uninit, p.region);
    else if (unwritten(st, p.region))
      st.store[p.region] = fresh("(copy)", p.type); // inside an unwritten record
    return;
  }
  if (v.kind == Value::Kind::Null) {
    // Remember that a valid pointer was replaced (DEREF_AFTER_NULL).
    if (const Value* old = st.store.find(p.region);
        old && (nullness(st, *old) == Nullness::NonNull ||
                (old->isSym() && u_.sym(old->id).op == "alloc") || old->flags))
      v.flags |= Value::kAfterValid;
  }
  overwrite(st, p.region);
  st.store[p.region] = v;
  noteStore(st, text, p, v);
}

bool Engine::deref(State& st, const Value& pointer, const ir::Node* node, const ir::Node* expr,
                   bool byCall) {
  DerefEvent e;
  e.node = node;
  e.pointer = pointer;
  e.name = exprText(expr);
  declRefs(expr, e.decls);
  e.byCall = byCall;
  e.write = written_.count(node) != 0;
  const Nullness n = nullness(st, pointer);
  // Passing an unchecked result to a callee that reads it: one report.
  const SymId origin = pointer.isSym() ? u_.sym(pointer.id).origin : 0;
  const bool unchecked = byCall && origin && u_.sym(origin).mayBeNull;
  if (pointer.kind == Value::Kind::Uninit) {
    emit(st, &Hooks::onUninitRead, UninitEvent{node, e.name, e.decls, typeOf(expr)});
    return true;
  }
  if (n != Nullness::Null)
    e.target = targetOf(pointer);
  emit(st, &Hooks::onDeref, e);
  if (byCall && !(unchecked && n == Nullness::Unknown))
    return true; // the callee may cope with it (memcpy of 0 bytes)
  if (n == Nullness::Null) {
    // Only a callee's test says so: the path ends, and nothing follows from it.
    const Facts* f = pointer.isSym() ? st.facts.find(pointer.id) : nullptr;
    if (!f || !f->assumed)
      lostObjects(st, node);
    return false;
  }
  if (pointer.isSym() && n == Nullness::Unknown) {
    setNonNull(st, pointer);
    st.facts[pointer.id].fromDeref = true;
  }
  return true;
}

void Engine::release(State& st, const Value& pointer, Family family, const ir::Node* node,
                     const ir::Node* expr) {
  if (nullness(st, pointer) == Nullness::Null)
    return;
  const bool descriptor = !isPointerValue(pointer);
  if (descriptor && (family != Family::Descriptor || !pointer.isSym()))
    return;
  RegionId target = targetOf(pointer);
  if (!target)
    return;
  // munmap of a part of a mapping is allowed.
  if (!descriptor && family != Family::Mapping) {
    if (const int cwe = misplaced(st, pointer, target)) {
      InvalidReleaseEvent bad;
      bad.node = node;
      bad.cwe = cwe;
      bad.name = exprText(expr);
      declRefs(expr, bad.decls);
      bad.target = u_.rootOf(target);
      emit(st, &Hooks::onInvalidRelease, bad);
      if (u_.rootKind(target) == RegionKind::Heap)
        st.objects[u_.rootOf(target)].escaped = true; // one defect, not a leak as well
      return;
    }
  }
  // `&p[0]` and a decayed block are the block.
  while (u_.get(target).kind == RegionKind::Element && u_.get(target).index == 0 &&
         u_.get(u_.get(target).parent).kind != RegionKind::Field)
    target = u_.get(target).parent;
  const RegionKind kind = u_.get(target).kind;
  if (kind != RegionKind::Heap && kind != RegionKind::Pointee)
    return; // &s->first, &p[i]: not something we track
  ReleaseEvent e;
  e.node = node;
  e.pointer = pointer;
  e.target = target;
  e.family = family;
  e.name = exprText(expr);
  declRefs(expr, e.decls);
  if (const Object* o = st.objects.find(target))
    e.before = *o;
  emit(st, &Hooks::onRelease, e);
  Object& o = st.objects[target];
  o.status = Object::Status::Freed;
  o.freeNode = node;
  PathEvent ev;
  ev.kind = PathEvent::Kind::Free;
  ev.node = node;
  ev.region = target;
  ev.target = e.decls.empty() ? -1 : e.decls.front();
  ev.sources = e.decls;
  ev.text = e.name;
  record(st, std::move(ev));
}

/// A release known from a declaration: `&local`, `&s->field` and `p + 1` are
/// given to it as to any unknown function, not reported. So is a `T**`: such a
/// function often releases `*argument` and clears it.
void Engine::releaseNamed(State& st, const Value& pointer, const ir::Node* node,
                          const ir::Node* expr) {
  const ir::Node* given = expr; // before the conversion to `void*`
  while (given && !given->kids.empty() &&
         (given->kind == ir::Node::Kind::Cast || strip(given) != given))
    given = given->kind == ir::Node::Kind::Cast ? given->kids.back() : strip(given);
  const ir::Type* type = typeOf(given);
  const bool slot = type && type->pointee && isPointerType(type->pointee);
  const RegionId target =
      !slot && pointer.isSym() && isPointerValue(pointer) ? targetOf(pointer) : 0;
  if (!target || misplaced(st, pointer, target)) {
    escape(st, pointer);
    return;
  }
  const Object* o = st.objects.find(target);
  release(st, pointer, o && o->family != Family::None ? o->family : Family::Malloc, node, expr);
}

void Engine::releasePointee(State& st, const Value& address, Family family, const ir::Node* node,
                            const ir::Node* expr) {
  if (!isPointerValue(address) || nullness(st, address) == Nullness::Null ||
      !deref(st, address, node, expr, true))
    return;
  const RegionId at = targetOf(address);
  const ir::Type* type = typeOf(expr);
  if (!at || !type || !type->pointee || !isPointerType(type->pointee))
    return;
  // `&p` names `p`.
  const ir::Node* operand = strip(expr);
  while (operand && operand->kind == ir::Node::Kind::Cast && !operand->kids.empty())
    operand = strip(operand->kids.back());
  const bool direct = operand && operand->kind == ir::Node::Kind::Unary &&
                      operand->opSpelling == "&" && !operand->kids.empty();
  if (direct)
    operand = strip(operand->kids.front());
  Place p{at, type->pointee};
  if (direct && operand && operand->kind == ir::Node::Kind::DeclRef) {
    p.decl = operand->declId;
    p.name = operand->name;
    p.refs = {operand->declId};
  }
  const Value held = load(st, p, node);
  release(st, held, family, node, direct ? operand : expr);
  store(st, p, Value::null());
}

int Engine::misplaced(const State& st, const Value& pointer, RegionId target) const {
  const auto named = [&](RegionId r) {
    const RegionKind k = u_.rootKind(r);
    return k == RegionKind::Local || k == RegionKind::Global || k == RegionKind::Literal;
  };
  if (const Object* o = st.objects.find(u_.rootOf(target)); o && o->family == Family::Stack)
    return 590;
  if (pointer.kind == Value::Kind::Addr) {
    if (named(target))
      return 590;
    if (u_.rootKind(target) == RegionKind::This)
      return 0; // delete this
    for (RegionId r = target; r != u_.rootOf(r); r = u_.get(r).parent) {
      if (u_.shifted(r) || (u_.get(r).kind == RegionKind::Element && u_.get(r).index > 0))
        return 761;
    }
    return 0;
  }
  // Pointer arithmetic: the sum of what was added to the base.
  Value base = pointer;
  long long moved = 0;
  bool nonZero = false, unknown = false;
  while (base.isSym()) {
    const SymInfo& info = u_.sym(base.id);
    if (!info.pointer || info.args.size() != 2 || (info.op != "+" && info.op != "-"))
      break;
    const bool first = isPointerValue(info.args[0]);
    const Value n = info.args[first ? 1 : 0];
    if (n.kind == Value::Kind::Int) {
      moved += info.op == "-" ? -n.bits : n.bits;
    } else {
      const auto r = knownRange(st, n);
      (r && !r->contains(0) && !nonZero ? nonZero : unknown) = true;
    }
    base = info.args[first ? 0 : 1];
  }
  if (base.kind == pointer.kind && base.id == pointer.id)
    return 0;
  if (base.kind == Value::Kind::Addr && named(base.id))
    return 590;
  // Of a pointer from elsewhere it is not known where its block starts.
  const bool start = base.isSym() && u_.sym(base.id).op == "alloc";
  return start && !unknown && (moved != 0 || nonZero) ? 761 : 0;
}

/// Values pointing at a recycled allocation instance become unknown; where
/// they are stored stays written.
void Engine::forgetRegionReferences(State& st, RegionId region) {
  forgetStrings(st, region);
  // A block still allocated goes on to exist, with what it holds: losing track
  // of it is our imprecision, not a leak of the program.
  if (const Object* o = st.objects.find(region); o && o->status == Object::Status::Allocated) {
    std::vector<RegionId> held;
    for (const auto& [at, v] : st.store) {
      const RegionId to = v.kind == Value::Kind::Addr ? v.id : v.isSym() ? u_.sym(v.id).region : 0;
      if (to && u_.rootOf(at) == region && u_.rootKind(to) == RegionKind::Heap &&
          u_.rootOf(to) != region)
        held.push_back(u_.rootOf(to));
    }
    for (const RegionId r : held)
      escapeRegion(st, r);
  }
  st.store.eraseIf([&](const auto& item) { return u_.rootOf(item.first) == region; });
  std::vector<std::pair<RegionId, bool>> stale;
  for (const auto& [at, v] : st.store) {
    const RegionId to = v.kind == Value::Kind::Addr ? v.id : v.isSym() ? u_.sym(v.id).region : 0;
    if (to && u_.rootOf(to) == region)
      stale.emplace_back(at, isPointerValue(v));
  }
  for (const auto& [at, pointer] : stale) {
    SymInfo info;
    info.op = "(recycled)";
    info.pointer = pointer;
    st.store[at] = Value::sym(u_.newSym(std::move(info)));
  }
}

Value Engine::allocate(State& st, const ir::Node* site, Family family, bool nonNull) {
  // Two instances per site tell "this iteration" from the earlier ones.
  int& count = st.allocations[site];
  count = std::min(count + 1, 2);
  const RegionId region = u_.region(RegionKind::Heap, 0, site->id, count);
  if (const Object* old = st.objects.find(region); old && old->status != Object::Status::None)
    forgetRegionReferences(st, region);
  Object o;
  o.status = Object::Status::Allocated;
  o.family = family;
  o.allocNode = site;
  st.objects[region] = o;
  if (family == Family::Malloc && site->kind == ir::Node::Kind::Call) {
    // malloc leaves the block unwritten; calloc and strdup do not.
    const ir::Node* callee = site->kids.empty() ? nullptr : strip(site->kids.front());
    if (callee && callee->name == "malloc")
      insertSorted(st.uninit, region);
  }
  SymInfo info;
  info.op = "alloc";
  info.pointer = true;
  info.region = region;
  info.source = site;
  info.mayBeNull = !nonNull;
  const ir::Type* type = typeOf(site);
  if (type && !isPointerType(type)) {
    if (const auto t = midend::intTypeOf(type)) { // open()
      info.op = "handle";
      info.pointer = false;
      info.mayBeNull = false;
      info.type = *t;
    }
  }
  const SymId s = u_.newSym(std::move(info));
  u_.sym(s).origin = s;
  if (nonNull)
    st.facts[s].nullness = Nullness::NonNull;
  return Value::sym(s);
}

} // namespace kagami::engine
