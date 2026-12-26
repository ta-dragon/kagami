// src/kagami/midend/range.h — integer interval lattice (T-18).
//
// Spec trace: docs/spec/02-architecture.md §4 (engine, range domain);
// docs/impl/0003 T-18/T-19.
//
// Closed intervals [lo, hi] over long long with saturating endpoints
// (LLONG_MIN / LLONG_MAX stand for ±∞). Bottom = !valid (empty
// interval). Operations: join (union hull), meet (intersection),
// Kleene widen. v0: no congruences / wrap-around tracking (T-39/T-40
// checkers work on top of the basic domain).

#pragma once

#include <optional>
#include <string>

namespace kagami::midend {

struct IntRange {
  bool valid = false; ///< false → bottom (empty)
  long long lo = 0;   ///< inclusive lower bound
  long long hi = -1;  ///< inclusive upper bound

  bool isEmpty() const { return !valid; }
  bool isFull() const;
  bool contains(long long v) const;

  std::string toString() const; ///< "[lo, hi]" / "bottom"

  friend bool operator==(const IntRange& a, const IntRange& b);
  friend bool operator!=(const IntRange& a, const IntRange& b);
};

/// Bottom / full / singleton constructors.
IntRange rangeEmpty();
IntRange rangeFull();
IntRange rangeOf(long long v);

/// Join: smallest interval containing both (union hull).
IntRange joinRange(const IntRange& a, const IntRange& b);

/// Meet: intersection; empty when disjoint.
IntRange meetRange(const IntRange& a, const IntRange& b);

/// Kleene widen: lower bound drops to -∞ when cur.lo < prev.lo,
/// upper bound rises to +∞ when cur.hi > prev.hi; otherwise stable.
/// Applying widen(p, c) twice converges after one step.
IntRange widenRange(const IntRange& prev, const IntRange& cur);

// --- Arithmetic over intervals (T-19) ---------------------------------------
//
// Signed long long with __int128 endpoint guards; overflow saturates
// the interval and raises the flag. Precise for + - * / %; bitwise,
// shifts and everything else return full (sound).

struct RangeArith {
  IntRange range;
  bool overflow = false; ///< signed endpoint overflow observed
};

RangeArith rangeAdd(const IntRange& a, const IntRange& b);
RangeArith rangeSub(const IntRange& a, const IntRange& b);
RangeArith rangeMul(const IntRange& a, const IntRange& b);
/// Truncating division / remainder. b containing 0 → full range
/// (sound; the div-by-zero checker re-derives the zero possibility).
RangeArith rangeDiv(const IntRange& a, const IntRange& b);
RangeArith rangeMod(const IntRange& a, const IntRange& b);

/// Unary: "-" negate, "~" / "!" → full (sound).
RangeArith rangeUnary(const std::string& op, const IntRange& a);

/// Dispatch by operator spelling; unknown ops → full.
RangeArith rangeBinaryOp(const std::string& op, const IntRange& a, const IntRange& b);

} // namespace kagami::midend