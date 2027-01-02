// src/kagami/midend/int_type.cpp — C integer semantics (review R13 / R24).

#include "midend/int_type.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <string>

namespace kagami::midend {

namespace {

constexpr IntType kInt{32, true, false};

bool isComparison(const std::string& op) {
  return op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=";
}

bool isSingleton(const IntRange& r) { return r.valid && r.lo == r.hi; }

} // namespace

std::optional<IntType> intTypeOf(const ir::Type* type) {
  using K = ir::Type::Kind;
  if (!type)
    return std::nullopt;
  switch (type->canonicalKind) {
  case K::Bool:
    return IntType{8, false, true};
  case K::Char:
  case K::SChar:
  case K::UChar:
  case K::Short:
  case K::UShort:
  case K::Int:
  case K::UInt:
  case K::Long:
  case K::ULong:
  case K::LongLong:
  case K::ULongLong:
  case K::WChar:
  case K::Char16:
  case K::Char32:
  case K::Enum:
    if (type->bitWidth == 0 || type->bitWidth > 64)
      return std::nullopt;
    return IntType{type->bitWidth, type->isSigned, false};
  default:
    return std::nullopt;
  }
}

std::optional<IntType> intTypeOf(const ir::Node& node) { return intTypeOf(node.type); }

std::optional<long long> literalValue(const ir::Node& literal) { return literal.intValue; }

IntType promoteType(IntType t) {
  if (t.isBool || t.width < 32)
    return kInt;
  return t;
}

IntType commonType(IntType a, IntType b) {
  a = promoteType(a);
  b = promoteType(b);
  if (a.isSigned == b.isSigned)
    return a.width >= b.width ? a : b;
  const IntType u = a.isSigned ? b : a;
  const IntType s = a.isSigned ? a : b;
  return u.width >= s.width ? u : s;
}

long long normalizeInt(std::uint64_t bits, IntType t) {
  if (t.isBool)
    return bits != 0;
  if (t.width >= 64)
    return static_cast<long long>(bits);
  const std::uint64_t mask = (std::uint64_t{1} << t.width) - 1;
  std::uint64_t v = bits & mask;
  if (t.isSigned && (v >> (t.width - 1)))
    v |= ~mask;
  return static_cast<long long>(v);
}

IntRange typeRange(IntType t) {
  IntRange r;
  r.valid = true;
  if (t.isBool) {
    r.lo = 0;
    r.hi = 1;
  } else if (t.width >= 64) {
    r.lo = t.isSigned ? LLONG_MIN : 0;
    r.hi = LLONG_MAX;
  } else if (t.isSigned) {
    r.hi = (1LL << (t.width - 1)) - 1;
    r.lo = -r.hi - 1;
  } else {
    r.lo = 0;
    r.hi = (1LL << t.width) - 1;
  }
  return r;
}

bool fitsType(const IntRange& r, IntType t) {
  const IntRange tr = typeRange(t);
  return r.valid && r.lo >= tr.lo && r.hi <= tr.hi;
}

FoldResult foldBinary(const std::string& op, long long a, IntType ta, long long b, IntType tb) {
  FoldResult out;
  out.type = kInt;
  if (op == "&&" || op == "||") {
    out.value = op == "&&" ? (a != 0 && b != 0) : (a != 0 || b != 0);
    return out;
  }
  if (op == "<<" || op == ">>") {
    out.type = promoteType(ta);
    const IntType amountType = promoteType(tb);
    const long long amount = normalizeInt(static_cast<std::uint64_t>(b), amountType);
    if ((amountType.isSigned && amount < 0) || static_cast<std::uint64_t>(amount) >= out.type.width)
      return out; // undefined
    const long long x = normalizeInt(static_cast<std::uint64_t>(a), out.type);
    if (op == ">>") {
      out.value = out.type.isSigned
                      ? x >> amount
                      : static_cast<long long>(static_cast<std::uint64_t>(x) >> amount);
      return out;
    }
    if (out.type.isSigned && (x < 0 || x > (typeRange(out.type).hi >> amount))) {
      out.overflow = true;
      return out;
    }
    out.value = normalizeInt(static_cast<std::uint64_t>(x) << amount, out.type);
    return out;
  }

  const IntType ct = commonType(ta, tb);
  const long long x = normalizeInt(static_cast<std::uint64_t>(a), ct);
  const long long y = normalizeInt(static_cast<std::uint64_t>(b), ct);
  const auto ux = static_cast<std::uint64_t>(x);
  const auto uy = static_cast<std::uint64_t>(y);

  if (isComparison(op)) {
    const bool less = ct.isSigned ? x < y : ux < uy;
    const bool equal = x == y;
    if (op == "<")
      out.value = less;
    else if (op == ">")
      out.value = !less && !equal;
    else if (op == "<=")
      out.value = less || equal;
    else if (op == ">=")
      out.value = !less;
    else if (op == "==")
      out.value = equal;
    else
      out.value = !equal;
    return out;
  }

  out.type = ct;
  if (op == "&" || op == "|" || op == "^") {
    out.value = normalizeInt(op == "&" ? ux & uy : op == "|" ? ux | uy : ux ^ uy, ct);
  } else if (op == "+" || op == "-" || op == "*") {
    if (!ct.isSigned) {
      out.value = normalizeInt(op == "+" ? ux + uy : op == "-" ? ux - uy : ux * uy, ct);
    } else {
      const RangeArith r = rangeBinaryOp(op, rangeOf(x), rangeOf(y));
      if (r.overflow || !fitsType(r.range, ct))
        out.overflow = true;
      else
        out.value = r.range.lo;
    }
  } else if (op == "/" || op == "%") {
    if (y == 0)
      return out;
    if (!ct.isSigned)
      out.value = normalizeInt(op == "/" ? ux / uy : ux % uy, ct);
    else if (y == -1 && x == typeRange(ct).lo)
      out.overflow = true;
    else
      out.value = op == "/" ? x / y : x % y;
  }
  return out;
}

FoldResult foldUnary(const std::string& op, long long a, IntType ta) {
  FoldResult out;
  out.type = promoteType(ta);
  const long long x = normalizeInt(static_cast<std::uint64_t>(a), out.type);
  if (op == "!") {
    out.type = kInt;
    out.value = a == 0;
  } else if (op == "+") {
    out.value = x;
  } else if (op == "~") {
    out.value = normalizeInt(~static_cast<std::uint64_t>(x), out.type);
  } else if (op == "-") {
    if (out.type.isSigned && x == typeRange(out.type).lo)
      out.overflow = true;
    else
      out.value = normalizeInt(std::uint64_t{0} - static_cast<std::uint64_t>(x), out.type);
  }
  return out;
}

std::optional<TypedRange> convertRange(const TypedRange& v, IntType to) {
  const IntRange& r = v.range;
  if (!r.valid)
    return std::nullopt;
  if (to.isBool) {
    if (isSingleton(r))
      return TypedRange{to, rangeOf(r.lo != 0)};
    return TypedRange{to, typeRange(to)};
  }
  // An unsigned 64-bit range that ends at LLONG_MAX stands for one without an
  // upper limit: as a signed value that may be negative.
  if (!v.type.isSigned && v.type.width >= 64 && to.isSigned && to.width >= 64 &&
      r.hi == LLONG_MAX && r.lo != r.hi)
    return std::nullopt;
  if (fitsType(r, to))
    return TypedRange{to, r};
  if (to.width >= 64)
    return std::nullopt; // negative → above LLONG_MAX: not representable
  const std::uint64_t span = static_cast<std::uint64_t>(r.hi) - static_cast<std::uint64_t>(r.lo);
  if (span >= (std::uint64_t{1} << to.width))
    return std::nullopt;
  IntRange w;
  w.valid = true;
  w.lo = normalizeInt(static_cast<std::uint64_t>(r.lo), to);
  w.hi = normalizeInt(static_cast<std::uint64_t>(r.hi), to);
  if (w.lo > w.hi)
    return std::nullopt;
  return TypedRange{to, w};
}

namespace {

/// Constant operands: exact folding.
RangeResult fromFold(const FoldResult& f) {
  RangeResult out;
  if (f.value && (f.type.isSigned || f.type.width < 64 || *f.value >= 0))
    out.value = TypedRange{f.type, rangeOf(*f.value)};
  return out;
}

/// `&`, `|`, `^`, `<<`, `>>` of operands that are not both constant. Of a
/// negative operand only `&` with a natural number and `>>` are known.
std::optional<TypedRange> bitRange(const std::string& op, const TypedRange& a,
                                   const TypedRange& b) {
  const bool shift = op == "<<" || op == ">>";
  const IntType ct = shift ? promoteType(a.type) : commonType(a.type, b.type);
  const auto x = convertRange(a, ct);
  const auto y = convertRange(b, shift ? promoteType(b.type) : ct);
  if (!x || !y)
    return std::nullopt;
  const IntRange &l = x->range, &r = y->range;
  // An unsigned 64-bit range that ends at LLONG_MAX has no known upper limit.
  const auto open = [](const TypedRange& v) {
    return !v.type.isSigned && v.type.width >= 64 && v.range.hi == LLONG_MAX;
  };
  const bool natural = l.lo >= 0 && r.lo >= 0;
  const auto known = [&](long long lo, long long hi) {
    return TypedRange{ct, IntRange{true, lo, hi}};
  };
  if (op == "&") {
    if (natural)
      return known(0, std::min(l.hi, r.hi));
    if (l.lo >= 0 && !open(*x))
      return known(0, l.hi);
    if (r.lo >= 0 && !open(*y))
      return known(0, r.hi);
  } else if ((op == "|" || op == "^") && natural && !open(*x) && !open(*y)) {
    return known(op == "|" ? std::max(l.lo, r.lo) : 0, largestUnion(l.hi, r.hi));
  } else if (shift && r.lo >= 0 && r.hi < static_cast<long long>(ct.width)) {
    if (op == ">>") {
      if (open(*x) && r.lo == 0)
        return std::nullopt;
      if (open(*x)) // up to UINT64_MAX >> n
        return known(l.lo >> r.hi, static_cast<long long>(~std::uint64_t{0} >> r.lo));
      return known(l.lo >= 0 ? l.lo >> r.hi : l.lo >> r.lo,
                   l.hi >= 0 ? l.hi >> r.lo : l.hi >> r.hi);
    }
    if (l.lo >= 0 && l.hi <= (typeRange(ct).hi >> r.hi))
      return known(l.lo << r.lo, l.hi << r.hi);
  }
  return std::nullopt;
}

} // namespace

long long largestUnion(long long x, long long y) {
  if (x < 0 || y < 0)
    return LLONG_MAX;
  // Where both have a bit, one of them may give it up for all lower ones.
  for (long long m = 1LL << 62; m; m >>= 1) {
    if (x & y & m)
      return ((x - m) | (m - 1)) | y;
  }
  return x | y;
}

RangeResult binaryRange(const std::string& op, const std::optional<TypedRange>& a,
                        const std::optional<TypedRange>& b) {
  RangeResult out;
  if (!a || !b || a->range.isEmpty() || b->range.isEmpty())
    return out;
  const bool arithmetic = op == "+" || op == "-" || op == "*" || op == "/" || op == "%";
  if (!arithmetic) {
    if (isSingleton(a->range) && isSingleton(b->range))
      return fromFold(foldBinary(op, a->range.lo, a->type, b->range.lo, b->type));
    if (isComparison(op) || op == "&&" || op == "||")
      out.value = TypedRange{kInt, IntRange{true, 0, 1}};
    else
      out.value = bitRange(op, *a, *b);
    return out;
  }

  const IntType ct = commonType(a->type, b->type);
  const auto x = convertRange(*a, ct);
  const auto y = convertRange(*b, ct);
  if (!x || !y)
    return out;
  const bool divides = op == "/" || op == "%";
  if (divides && y->range.contains(0))
    return out;
  const RangeArith r = rangeBinaryOp(op, x->range, y->range);
  out.exact = r.range;
  if (ct.isSigned) {
    // INT_MIN % -1 is undefined although its mathematical result fits.
    const bool minRem = op == "%" && y->range.contains(-1) && x->range.contains(typeRange(ct).lo);
    if (r.overflow || minRem || !fitsType(r.range, ct))
      out.overflow = true;
    else
      out.value = TypedRange{ct, r.range};
  } else if (!r.overflow) {
    out.value = convertRange(TypedRange{ct, r.range}, ct); // wrap-around is defined
  }
  return out;
}

RangeResult unaryRange(const std::string& op, const std::optional<TypedRange>& a) {
  RangeResult out;
  if (!a || a->range.isEmpty())
    return out;
  if (op == "!") {
    if (isSingleton(a->range))
      return fromFold(foldUnary(op, a->range.lo, a->type));
    out.value = TypedRange{kInt, IntRange{true, 0, 1}};
    return out;
  }
  const IntType pt = promoteType(a->type);
  const auto x = convertRange(*a, pt);
  if (!x)
    return out;
  if (op == "+") {
    out.value = x;
  } else if (op == "~") {
    if (isSingleton(x->range))
      return fromFold(foldUnary(op, x->range.lo, pt));
  } else if (op == "-") {
    const RangeArith r = rangeUnary("-", x->range);
    out.exact = r.range;
    if (pt.isSigned) {
      if (r.overflow || !fitsType(r.range, pt))
        out.overflow = true;
      else
        out.value = TypedRange{pt, r.range};
    } else if (!r.overflow) {
      out.value = convertRange(TypedRange{pt, r.range}, pt);
    }
  }
  return out;
}

} // namespace kagami::midend
