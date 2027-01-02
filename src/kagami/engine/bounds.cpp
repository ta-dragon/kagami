// src/kagami/engine/bounds.cpp — bounds of values on the current path.

#include "engine/bounds.h"

#include "midend/int_type.h"

#include <algorithm>
#include <climits>

namespace kagami::engine {

std::optional<long long> combine(const std::string& op, std::optional<long long> a,
                                 std::optional<long long> b) {
  if (!a || !b)
    return std::nullopt;
  const auto r = midend::rangeBinaryOp(op, midend::rangeOf(*a), midend::rangeOf(*b));
  if (r.overflow || !r.range.valid)
    return std::nullopt;
  return r.range.lo;
}

namespace {

/// The least `a - b` the comparisons of the path allow (`if (b > a) b = a`).
std::optional<long long> leastDifference(const Context& context, const Value& a, const Value& b) {
  if (sameValue(a, b))
    return 0;
  std::optional<long long> least;
  for (const Relation& r : context.state().relations) {
    if (r.op != 0 && r.truth && sameValue(r.a, b) && sameValue(r.b, a))
      least = std::max(least.value_or(0), r.op == 1 ? 1LL : 0LL); // b <(=) a
    if (r.op != 0 && !r.truth && sameValue(r.a, a) && sameValue(r.b, b))
      least = std::max(least.value_or(0), r.op == 2 ? 1LL : 0LL); // !(a <(=) b)
  }
  return least;
}

void tighten(Bounds& to, const Bounds& by) {
  if (by.lo)
    to.lo = to.lo ? std::max(*to.lo, *by.lo) : *by.lo;
  if (by.hi)
    to.hi = to.hi ? std::min(*to.hi, *by.hi) : *by.hi;
}

Bounds bounds(const Context& context, const Value& v, int depth);

/// Bounds of an interned expression from those of its operands; nullopt for
/// anything that is not arithmetic.
std::optional<Bounds> derived(const Context& context, const SymInfo& info, int depth) {
  const std::string& op = info.op;
  if (info.args.size() == 1) {
    const Bounds a = bounds(context, info.args[0], depth);
    if (op == "-")
      return subtract({0, 0}, a);
    if (op.rfind("cast", 0) == 0 && info.type) {
      const auto type = midend::typeRange(*info.type);
      const bool fits = a.lo && a.hi && *a.lo >= type.lo && *a.hi <= type.hi;
      return fits ? a : Bounds{};
    }
    return std::nullopt;
  }
  if (info.args.size() != 2 || (op != "+" && op != "-" && op != "*" && op != "/" && op != "%" &&
                                op != "<<" && op != ">>" && op != "&" && op != "|" && op != "^"))
    return std::nullopt;
  const Bounds a = bounds(context, info.args[0], depth);
  const Bounds b = bounds(context, info.args[1], depth);
  Bounds out;
  const bool natural = a.lo && *a.lo >= 0;
  if (op == "+") {
    out = add(a, b);
  } else if (op == "-") {
    out = subtract(a, b);
    if (const auto least = leastDifference(context, info.args[0], info.args[1]))
      tighten(out, {least, std::nullopt});
  } else if (op == "*") {
    out = multiply(a, b);
  } else if (op == "/" && b.exact() && *b.lo > 0) {
    out = {combine("/", a.lo, b.lo), combine("/", a.hi, b.lo)};
  } else if (op == "%" && b.exact() && *b.lo > 0 && natural && a.hi) {
    out = {0, std::min(*a.hi, *b.lo - 1)};
  } else if (op == "<<" && b.exact() && *b.lo >= 0 && *b.lo < 62 && natural) {
    out = multiply(a, {1LL << *b.lo, 1LL << *b.lo});
  } else if (op == "<<" && a.exact() && *a.lo > 0 && b.lo && b.hi && *b.lo >= 0 && *b.hi < 62 &&
             *a.lo <= (LLONG_MAX >> *b.hi)) {
    out = {*a.lo << *b.lo, *a.lo << *b.hi}; // `1 << (3 * level)`
  } else if (op == ">>" && b.exact() && *b.lo >= 0 && *b.lo < 63 && natural) {
    out = {*a.lo >> *b.lo, std::nullopt};
    if (a.hi)
      out.hi = *a.hi >> *b.lo;
  } else if (op == "&" && a.exact() && b.exact()) {
    out = {*a.lo & *b.lo, *a.lo & *b.lo}; // `(4 - align) & 3` of an `align` found to be 0
  } else if (op == "&" && natural && a.hi && b.lo && *b.lo >= 0 && b.hi) {
    out = {0, std::min(*a.hi, *b.hi)};
  } else if ((op == "|" || op == "^") && natural && b.lo && *b.lo >= 0) {
    out.lo = op == "|" ? std::max(*a.lo, *b.lo) : 0;
    if (a.hi && b.hi)
      out.hi = midend::largestUnion(*a.hi, *b.hi);
  }
  return out;
}

Bounds bounds(const Context& context, const Value& v, int depth) {
  if (v.kind == Value::Kind::Int) {
    if (!v.type.isSigned && v.type.width >= 64 && v.bits < 0)
      return {}; // above LLONG_MAX
    return {v.bits, v.bits};
  }
  if (!v.isSym() || depth > 6)
    return {};
  const SymInfo& info = context.universe().sym(v.id);
  if (info.pointer)
    return {};
  const auto facts = context.knownRange(v);
  if (facts && facts->lo == facts->hi)
    return {facts->lo, facts->lo};

  // Sides which only reflect the limit of a type are no evidence (Facts).
  const Facts* open = context.facts(v);
  const bool lowOpen = open && open->openLow, highOpen = open && open->openHigh;

  Bounds out;
  const auto from =
      info.interned ? derived(context, info, depth + 1) : std::optional<Bounds>(std::nullopt);
  if (from) {
    out = *from;
    if (info.type) { // outside the type: the operation wraps or overflows
      const auto type = midend::typeRange(*info.type);
      const auto outside = [&](const std::optional<long long>& x) {
        return x && (*x < type.lo || *x > type.hi);
      };
      if (outside(out.lo) || outside(out.hi))
        out = {};
    }
    // A condition can only tighten what the operands give.
    if (facts && out.lo && !lowOpen)
      out.lo = std::max(*out.lo, facts->lo);
    if (facts && out.hi && !highOpen)
      out.hi = std::min(*out.hi, facts->hi);
    // The operands put it above what was tested: keep the contradiction, so
    // that nothing is reported of it.
    if (facts && out.lo && !out.hi && !highOpen && facts->hi < *out.lo)
      out.hi = facts->hi;
  } else if (facts) {
    const auto type = info.type ? midend::typeRange(*info.type) : midend::IntRange{};
    if (!lowOpen && (!info.type || facts->lo != type.lo))
      out.lo = facts->lo;
    if (!highOpen && (!info.type || facts->hi != type.hi))
      out.hi = facts->hi;
  }

  // Comparisons between two unknown values.
  const auto same = [&](const Value& x) { return x.isSym() && x.id == v.id; };
  for (const Relation& r : context.state().relations) {
    if (r.op == 0 || same(r.a) == same(r.b))
      continue;
    const long long strict = (r.op == 1) == r.truth ? 1 : 0;
    const Bounds other = bounds(context, same(r.a) ? r.b : r.a, depth + 2);
    Bounds limit;
    if (same(r.a) == r.truth) // v <(=) b, or !(a <(=) v)
      limit.hi = combine("-", other.hi, strict);
    else
      limit.lo = combine("+", other.lo, strict);
    tighten(out, limit);
  }
  return out;
}

} // namespace

std::string Bounds::str() const {
  return "[" + (lo ? std::to_string(*lo) : std::string("?")) + ", " +
         (hi ? std::to_string(*hi) : std::string("?")) + "]";
}

Bounds boundsOf(const Context& context, const Value& v) { return bounds(context, v, 0); }

Bounds add(const Bounds& a, const Bounds& b) {
  return {combine("+", a.lo, b.lo), combine("+", a.hi, b.hi)};
}

Bounds together(const Bounds& a, const Bounds& b) {
  Bounds out = add(a, b);
  if (a.exact() || b.exact())
    return out;
  const auto one = combine("+", a.hi, b.lo), other = combine("+", a.lo, b.hi);
  if (out.hi && (one || other))
    out.hi = std::max(one.value_or(LLONG_MIN), other.value_or(LLONG_MIN));
  if (out.lo && out.hi && (one || other))
    out.lo = std::max(*out.lo, std::min(one.value_or(LLONG_MAX), other.value_or(LLONG_MAX)));
  return out;
}

Bounds subtract(const Bounds& a, const Bounds& b) {
  return {combine("-", a.lo, b.hi), combine("-", a.hi, b.lo)};
}

Bounds multiply(const Bounds& a, const Bounds& b) {
  // A constant factor scales whichever sides are known.
  if (a.exact() || b.exact()) {
    const Bounds& x = a.exact() ? b : a;
    const auto c = a.exact() ? a.lo : b.lo;
    if (*c >= 0)
      return {combine("*", x.lo, c), combine("*", x.hi, c)};
    return {combine("*", x.hi, c), combine("*", x.lo, c)};
  }
  if (a.lo && b.lo && *a.lo >= 0 && *b.lo >= 0)
    return {combine("*", a.lo, b.lo), combine("*", a.hi, b.hi)};
  if (!a.lo || !a.hi || !b.lo || !b.hi)
    return {};
  Bounds out;
  for (const auto x : {a.lo, a.hi}) {
    for (const auto y : {b.lo, b.hi}) {
      const auto p = combine("*", x, y);
      if (!p)
        return {};
      out.lo = out.lo ? std::min(*out.lo, *p) : *p;
      out.hi = out.hi ? std::max(*out.hi, *p) : *p;
    }
  }
  return out;
}

Bounds divide(const Bounds& a, long long d) {
  const auto down = [&](long long x) { return x >= 0 ? x / d : -((-x + d - 1) / d); };
  Bounds out;
  if (d > 0 && a.lo)
    out.lo = down(*a.lo);
  if (d > 0 && a.hi)
    out.hi = down(*a.hi);
  return out;
}

} // namespace kagami::engine
