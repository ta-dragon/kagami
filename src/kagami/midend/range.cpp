// src/kagami/midend/range.cpp — interval lattice implementation.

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
  // Lower bound: keep prev.lo unless cur drops below → -∞.
  r.lo = (cur.lo < prev.lo) ? kMin : prev.lo;
  // Upper bound: keep prev.hi unless cur rises above → +∞.
  r.hi = (cur.hi > prev.hi) ? kMax : prev.hi;
  // A bound that was never finite stays where widen put it.
  if (prev.lo == kMin)
    r.lo = kMin;
  if (prev.hi == kMax)
    r.hi = kMax;
  return r;
}

} // namespace kagami::midend