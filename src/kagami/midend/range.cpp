// src/kagami/midend/range.cpp  Einterval lattice implementation.

#include "midend/range.h"

#include <algorithm>
#include <climits>

namespace kagami::midend {

namespace {
constexpr long long kMin = LLONG_MIN;
constexpr long long kMax = LLONG_MAX;
} // namespace

bool IntRange::isFull() const { return valid && lo == kMin && hi == kMax; }

bool IntRange::contains(long long v) const { return valid && v >= lo && v <= hi; }

std::string IntRange::toString() const {
  if (!valid)
    return "bottom";
  return "[" + std::to_string(lo) + ", " + std::to_string(hi) + "]";
}

bool operator==(const IntRange& a, const IntRange& b) {
  return a.valid == b.valid && (!a.valid || (a.lo == b.lo && a.hi == b.hi));
}

bool operator!=(const IntRange& a, const IntRange& b) { return !(a == b); }

IntRange rangeEmpty() { return IntRange{}; }

IntRange rangeFull() {
  IntRange r;
  r.valid = true;
  r.lo = kMin;
  r.hi = kMax;
  return r;
}

IntRange rangeOf(long long v) {
  IntRange r;
  r.valid = true;
  r.lo = v;
  r.hi = v;
  return r;
}

IntRange joinRange(const IntRange& a, const IntRange& b) {
  if (a.isEmpty())
    return b;
  if (b.isEmpty())
    return a;
  IntRange r;
  r.valid = true;
  r.lo = std::min(a.lo, b.lo);
  r.hi = std::max(a.hi, b.hi);
  return r;
}

IntRange meetRange(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return rangeEmpty();
  IntRange r;
  r.valid = true;
  r.lo = std::max(a.lo, b.lo);
  r.hi = std::min(a.hi, b.hi);
  if (r.lo > r.hi)
    return rangeEmpty(); // disjoint
  return r;
}

IntRange widenRange(const IntRange& prev, const IntRange& cur) {
  if (prev.isEmpty())
    return cur;
  if (cur.isEmpty())
    return prev;
  IntRange r;
  r.valid = true;
  // Lower bound: keep prev.lo unless cur drops below ↁE-∁E
  r.lo = (cur.lo < prev.lo) ? kMin : prev.lo;
  // Upper bound: keep prev.hi unless cur rises above ↁE+∁E
  r.hi = (cur.hi > prev.hi) ? kMax : prev.hi;
  // A bound that was never finite stays where widen put it.
  if (prev.lo == kMin)
    r.lo = kMin;
  if (prev.hi == kMax)
    r.hi = kMax;
  return r;
}

// --- Arithmetic (T-19) -------------------------------------------------------
//
// Signed long long with overflow-checked endpoint arithmetic (portable:
// check-then-compute, no __int128 ? MSVC x86 lacks it). Overflow
// saturates the endpoint and raises the flag. Precise for + - * / %;
// bitwise, shifts and everything else return full (sound).

namespace {

IntRange iv(bool valid, long long lo, long long hi) {
  IntRange r;
  r.valid = valid;
  r.lo = lo;
  r.hi = hi;
  return r;
}

/// Overflow-checked sum (saturating).
std::pair<long long, bool> addSat(long long x, long long y) {
  if (y > 0 && x > kMax - y)
    return {kMax, true};
  if (y < 0 && x < kMin - y)
    return {kMin, true};
  return {x + y, false};
}

/// Overflow-checked difference (saturating).
std::pair<long long, bool> subSat(long long x, long long y) {
  if (y < 0 && x > kMax + y)
    return {kMax, true};
  if (y >= 0 && x < kMin + y)
    return {kMin, true};
  return {x - y, false};
}

/// Overflow-checked product (saturating).
std::pair<long long, bool> mulSat(long long x, long long y) {
  if (x == 0 || y == 0)
    return {0, false};
  bool neg = (x < 0) != (y < 0);
  if (x == kMin || y == kMin) {
    long long other = (x == kMin) ? y : x;
    if (other == 0)
      return {0, false};
    if (other == 1)
      return {kMin, false};
    if (other == -1)
      return {kMax, true}; // kMin * -1 = 2^63
    return {neg ? kMin : kMax, true};
  }
  long long ax = x < 0 ? -x : x;
  long long ay = y < 0 ? -y : y;
  if (ax > kMax / ay)
    return {neg ? kMin : kMax, true};
  long long p = ax * ay; // safe: ax <= kMax / ay
  return {neg ? -p : p, false};
}

/// Division corner with the kMin / -1 saturation guard.
long long divCorner(long long x, long long y) {
  if (x == kMin && y == -1)
    return kMax;
  return x / y;
}

/// |v| without overflow (|kMin| = 2^63).
unsigned long long magnitude(long long v) {
  return v < 0 ? 0ULL - static_cast<unsigned long long>(v) : static_cast<unsigned long long>(v);
}

RangeArith boxArith(long long lo, long long hi, bool ovf) {
  RangeArith r;
  r.range = iv(true, lo, hi);
  r.overflow = ovf;
  return r;
}

} // namespace

RangeArith rangeAdd(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  auto [lo, o1] = addSat(a.lo, b.lo);
  auto [hi, o2] = addSat(a.hi, b.hi);
  return boxArith(lo, hi, o1 || o2);
}

RangeArith rangeSub(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  auto [lo, o1] = subSat(a.lo, b.hi);
  auto [hi, o2] = subSat(a.hi, b.lo);
  return boxArith(lo, hi, o1 || o2);
}

RangeArith rangeMul(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  long long corners[4];
  bool ovf = false;
  const long long xs[2] = {a.lo, a.hi};
  const long long ys[2] = {b.lo, b.hi};
  int ci = 0;
  for (long long x : xs) {
    for (long long y : ys) {
      auto [p, o] = mulSat(x, y);
      corners[ci++] = p;
      ovf = ovf || o;
    }
  }
  long long lo = corners[0], hi = corners[0];
  for (long long c : corners) {
    if (c < lo)
      lo = c;
    if (c > hi)
      hi = c;
  }
  return boxArith(lo, hi, ovf);
}

RangeArith rangeDiv(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  if (b.lo <= 0 && b.hi >= 0)
    return {rangeFull(), false}; // divisor may be 0 ↁEsound full
  long long q[4] = {divCorner(a.lo, b.lo), divCorner(a.lo, b.hi), divCorner(a.hi, b.lo),
                    divCorner(a.hi, b.hi)};
  long long lo = q[0], hi = q[0];
  for (long long x : q) {
    if (x < lo)
      lo = x;
    if (x > hi)
      hi = x;
  }
  RangeArith r;
  r.range = iv(true, lo, hi);
  r.overflow = a.contains(kMin) && b.contains(-1);
  return r;
}

RangeArith rangeMod(const IntRange& a, const IntRange& b) {
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  if (b.lo <= 0 && b.hi >= 0)
    return {rangeFull(), false};
  // |a % b| ≤ min(max|b| - 1, max|a|); the sign follows a.
  const unsigned long long amax = std::max(magnitude(a.lo), magnitude(a.hi));
  const unsigned long long bmax = std::max(magnitude(b.lo), magnitude(b.hi));
  // bmax ≥ 1 (0 is excluded) and bmax - 1 ≤ kMax.
  const long long mag = static_cast<long long>(std::min(bmax - 1, amax));
  RangeArith r;
  if (a.lo >= 0) {
    r.range = iv(true, 0, mag);
  } else if (a.hi <= 0) {
    r.range = iv(true, -mag, 0);
  } else {
    r.range = iv(true, -mag, mag);
  }
  r.overflow = a.contains(kMin) && b.contains(-1);
  return r;
}

RangeArith rangeUnary(const std::string& op, const IntRange& a) {
  if (a.isEmpty())
    return {rangeEmpty(), false};
  if (op == "-") {
    // -[lo, hi] = [-hi, -lo] with saturation (0 - kMin overflows).
    auto [lo, o1] = subSat(0, a.hi);
    auto [hi, o2] = subSat(0, a.lo);
    return boxArith(lo, hi, o1 || o2);
  }
  return {rangeFull(), false}; // ~ ! ↁEsound full
}

RangeArith rangeBinaryOp(const std::string& op, const IntRange& a, const IntRange& b) {
  if (op == "+")
    return rangeAdd(a, b);
  if (op == "-")
    return rangeSub(a, b);
  if (op == "*")
    return rangeMul(a, b);
  if (op == "/")
    return rangeDiv(a, b);
  if (op == "%")
    return rangeMod(a, b);
  // Bitwise / shifts / comparisons ↁEsound full.
  if (a.isEmpty() || b.isEmpty())
    return {rangeEmpty(), false};
  return {rangeFull(), false};
}

} // namespace kagami::midend