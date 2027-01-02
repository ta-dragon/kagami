// src/kagami/checkers/taint_values.cpp

#include "checkers/taint_values.h"

#include "midend/int_type.h"

#include <algorithm>
#include <climits>

namespace kagami::checkers {

using engine::Taint;
using engine::Value;
using midend::IntRange;
using midend::IntType;

namespace {

Reach exactly(long long v) { return {v, v}; }

/// One corner of an interval operation; saturates and remembers which way.
void corner(Reach& out, const std::string& op, long long x, long long y) {
  const auto r = midend::rangeBinaryOp(op, midend::rangeOf(x), midend::rangeOf(y));
  long long lo = r.range.lo, hi = r.range.hi;
  if (r.overflow) {
    const bool negative = op == "+" ? x < 0 : op == "-" ? x < 0 : (x < 0) != (y < 0);
    (negative ? out.below : out.above) = true;
    lo = hi = negative ? LLONG_MIN : LLONG_MAX;
  }
  out.lo = out.lo ? std::min(*out.lo, lo) : lo;
  out.hi = out.hi ? std::max(*out.hi, hi) : hi;
}

Reach typeReach(IntType t) {
  const IntRange r = midend::typeRange(t);
  return {r.lo, r.hi};
}

Reach reach(const engine::Context& context, const Value& v, int depth);

/// The values an expression gives from those of its operands.
std::optional<Reach> derived(const engine::Context& context, const engine::SymInfo& info,
                             int depth) {
  const std::string& op = info.op;
  if (!info.type)
    return std::nullopt;
  if (info.args.size() == 1) {
    const Reach a = reach(context, info.args[0], depth);
    if (op.rfind("cast", 0) == 0)
      return reachConverted(a, *info.type);
    if (op == "-")
      return reachBinary("-", exactly(0), a);
    return std::nullopt;
  }
  if (info.args.size() != 2)
    return std::nullopt;
  const Reach a = reach(context, info.args[0], depth);
  const Reach b = reach(context, info.args[1], depth);
  const bool natural = a.lo && *a.lo >= 0;
  if (op == "+" || op == "-" || op == "*")
    return reachBinary(op, a, b);
  if (op == "/") {
    if (b.exact() && *b.lo > 0 && a.lo && a.hi)
      return Reach{*a.lo / *b.lo, *a.hi / *b.lo};
    return natural && b.lo && *b.lo >= 0 ? Reach{0, a.hi} : Reach{};
  }
  if (op == "%") {
    if (b.exact() && *b.lo > 0)
      return natural ? Reach{0, a.hi ? std::min(*a.hi, *b.lo - 1) : *b.lo - 1}
                     : Reach{1 - *b.lo, *b.lo - 1};
    return natural && b.lo && *b.lo >= 0 && b.hi ? Reach{0, *b.hi} : Reach{};
  }
  if (op == "&") {
    if (b.exact() && *b.lo >= 0)
      return Reach{0, *b.lo};
    if (a.exact() && *a.lo >= 0)
      return Reach{0, *a.lo};
    return Reach{};
  }
  if (op == ">>") {
    if (b.exact() && *b.lo >= 0 && *b.lo < 63 && natural) {
      Reach out{*a.lo >> *b.lo, std::nullopt};
      if (a.hi)
        out.hi = *a.hi >> *b.lo;
      return out;
    }
    return Reach{};
  }
  // A byte moved to its place in a word (`c1 << 8`) keeps its limits.
  if (op == "<<" && b.exact() && *b.lo >= 0 && *b.lo < 32 && natural && a.hi && !a.above &&
      *a.hi <= (LLONG_MAX >> *b.lo))
    return Reach{*a.lo << *b.lo, *a.hi << *b.lo};
  // Mixed bits of numbers nothing limits (rand() << 30 ^ rand()): any value.
  if (op == "<<" || op == "|" || op == "^") {
    for (const Value& x : info.args) {
      const auto t = context.taintOf(x);
      if (t && !t->has(Taint::kChecks | Taint::kByte | Taint::kCharacter))
        return typeReach(*info.type);
    }
    return Reach{};
  }
  return std::nullopt;
}

Reach reach(const engine::Context& context, const Value& v, int depth) {
  if (v.kind == Value::Kind::Int) {
    if (!v.type.isSigned && v.type.width >= 64 && v.bits < 0)
      return {}; // above LLONG_MAX
    return exactly(v.bits);
  }
  if (!v.isSym() || depth > 6)
    return {};
  const engine::SymInfo& info = context.universe().sym(v.id);
  if (info.pointer)
    return {};
  const engine::Facts* facts = context.facts(v);
  const std::optional<IntRange> known = context.knownRange(v);
  if (known && known->lo == known->hi)
    return exactly(known->lo);
  const bool lowOpen = facts && facts->openLow, highOpen = facts && facts->openHigh;

  std::optional<Reach> from =
      info.interned && !info.args.empty() ? derived(context, info, depth + 1) : std::nullopt;
  // `labs(x)` is no further from zero than x.
  if (!from &&
      (info.op == "abs" || info.op == "labs" || info.op == "llabs" || info.op == "imaxabs")) {
    if (const auto taint = context.taintOf(v); taint && taint->alias && taint->alias != v.id) {
      const Reach a = reach(context, Value::sym(taint->alias), depth + 1);
      if (a.lo && a.hi && !a.below && !a.above && *a.lo > LLONG_MIN)
        from = Reach{0, std::max(-*a.lo, *a.hi)};
    }
  }
  // A number put together from bytes of input: its limits are known, those of
  // its parts are not.
  if (from && !from->lo && !from->hi && known && context.taintOf(v))
    from = Reach{known->lo, known->hi};
  // A test made inside a callee limits what arrives, as any other does.
  const std::optional<IntRange> tested = context.testedRange(v);
  Reach out;
  if (from) {
    out = *from;
  } else if (const auto taint = context.taintOf(v); taint && info.type) {
    IntRange r = midend::typeRange(*info.type);
    if (taint->bits && taint->bits < 63)
      r = midend::meetRange(r, IntRange{true, 0, (1LL << taint->bits) - 1});
    if (taint->has(Taint::kByte))
      r = midend::meetRange(r, IntRange{true, -1, 255});
    if (!taint->external() && taint->has(Taint::kRandom))
      r = midend::meetRange(r, IntRange{true, 0, INT_MAX});
    out = {r.lo, r.hi};
    // Compared with something: without a number for it, no claim.
    if (taint->has(Taint::kLow) && (!tested || tested->lo <= r.lo))
      out.lo.reset();
    if (taint->has(Taint::kHigh) && (!tested || tested->hi >= r.hi))
      out.hi.reset();
    if (lowOpen && tested && tested->lo > r.lo)
      out.lo.reset();
    if (highOpen && tested && tested->hi < r.hi)
      out.hi.reset();
  }
  // What conditions established about this very value.
  if (tested) {
    if (!lowOpen && out.lo && tested->lo > *out.lo)
      out.lo = tested->lo, out.below = false;
    if (!highOpen && out.hi && tested->hi < *out.hi)
      out.hi = tested->hi, out.above = false;
  }
  if (known) {
    // A number not computed from input: only what the path showed.
    if (!from && !context.taintOf(v)) {
      const auto type = info.type ? midend::typeRange(*info.type) : IntRange{};
      if (!lowOpen && (!info.type || known->lo != type.lo))
        out.lo = known->lo;
      if (!highOpen && (!info.type || known->hi != type.hi))
        out.hi = known->hi;
    }
  }
  if (facts) {
    while (out.lo && out.hi && *out.lo < *out.hi && engine::contains(facts->excluded, *out.lo))
      ++*out.lo;
    while (out.lo && out.hi && *out.lo < *out.hi && engine::contains(facts->excluded, *out.hi))
      --*out.hi;
  }
  return out;
}

} // namespace

std::string Reach::str() const {
  return "[" + (lo ? std::to_string(*lo) : std::string("?")) + ", " +
         (hi ? std::to_string(*hi) : std::string("?")) + "]";
}

Reach reachOf(const engine::Context& context, const Value& v) { return reach(context, v, 0); }

Reach reachBinary(const std::string& op, const Reach& a, const Reach& b) {
  Reach out;
  if (op == "+" || op == "-") {
    const bool minus = op == "-";
    const auto& low = minus ? b.hi : b.lo;
    const auto& high = minus ? b.lo : b.hi;
    Reach x, y;
    if (a.lo && low)
      corner(x, op, *a.lo, *low);
    if (a.hi && high)
      corner(y, op, *a.hi, *high);
    out.lo = x.lo;
    out.hi = y.hi;
    out.below = a.lo && low && (x.below || a.below);
    out.above = a.hi && high && (y.above || a.above);
    return out;
  }
  if (op != "*")
    return out;
  if (a.lo && a.hi && b.lo && b.hi) {
    for (const long long x : {*a.lo, *a.hi}) {
      for (const long long y : {*b.lo, *b.hi})
        corner(out, op, x, y);
    }
    return out;
  }
  if ((a.exact() && *a.lo >= 0) || (b.exact() && *b.lo >= 0)) {
    const long long c = a.exact() && *a.lo >= 0 ? *a.lo : *b.lo;
    const Reach& x = a.exact() && *a.lo >= 0 ? b : a;
    Reach low, high;
    if (x.lo)
      corner(low, op, *x.lo, c);
    if (x.hi)
      corner(high, op, *x.hi, c);
    out.lo = low.lo;
    out.hi = high.hi;
    out.below = low.below;
    out.above = high.above;
  }
  return out;
}

Reach reachConverted(const Reach& r, IntType type) {
  const IntRange t = midend::typeRange(type);
  const bool low = r.below || (r.lo && *r.lo < t.lo);
  const bool high = r.above || (r.hi && *r.hi > t.hi);
  if (!low && !high)
    return r;
  // A negative number made unsigned: the conversion checker's business; the
  // bounds of the non-negative values stay.
  if (!type.isSigned && !high)
    return {0, r.hi};
  return {t.lo, t.hi};
}

std::optional<Taint> externalValue(const engine::Context& context, const Value& v) {
  auto t = context.taintOf(v);
  return t && t->external() ? t : std::nullopt;
}

std::optional<Taint> externalText(const engine::Context& context, const Value& pointer) {
  auto t = context.textTaint(pointer);
  return t && t->external() ? t : std::nullopt;
}

std::string sourceName(const Taint& taint) {
  const ir::Node* n = taint.source;
  if (!n)
    return "outside the program";
  if (n->kind == ir::Node::Kind::ParmVar)
    return n->name;
  if (n->kind == ir::Node::Kind::ArraySubscript || n->kind == ir::Node::Kind::Unary ||
      n->kind == ir::Node::Kind::Cast || n->kind == ir::Node::Kind::DeclRef)
    return "the bytes of a buffer";
  if (n->kind == ir::Node::Kind::Call && !n->kids.empty()) {
    // The name is that of the reference; wrappers around it have other ones.
    const ir::Node* callee = n->kids.front();
    while (callee && callee->kind != ir::Node::Kind::DeclRef &&
           callee->kind != ir::Node::Kind::MemberRef && !callee->kids.empty())
      callee = callee->kids.back();
    if (callee && callee->name.rfind("operator", 0) != 0 && !callee->name.empty() &&
        callee->name != "cin" && callee->name != "wcin") // `cin >> x` reads it
      return callee->name + "()";
  }
  return "std::cin";
}

void describeSource(engine::Context::Report& report, const Taint& taint, const std::string& what) {
  report.origin = taint.source;
  std::string note = (taint.external() ? "data from " : "a value of ") + sourceName(taint);
  if (taint.source && taint.source->loc.line)
    note += " (line " + std::to_string(taint.source->loc.line) + ")";
  report.defect.notes.push_back(note + " " + what);
}

const ir::Node* argumentOf(const engine::CallEvent& event, size_t i) {
  // A constructor call lists only its arguments, every other call the callee
  // first.
  const size_t at = event.name.rfind("new:", 0) == 0 ? i : i + 1;
  return at < event.node->kids.size() ? event.node->kids[at] : nullptr;
}

} // namespace kagami::checkers
