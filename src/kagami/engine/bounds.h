// src/kagami/engine/bounds.h — what the current path proves about an integer.

#pragma once

#include "engine/path_engine.h"

#include <optional>
#include <string>

namespace kagami::engine {

/// Bounds the path has evidence for: a constant or a condition. The limits of
/// a type are not evidence, so an unconstrained value has neither side.
struct Bounds {
  std::optional<long long> lo, hi;
  bool exact() const { return lo && hi && *lo == *hi; }
  std::string str() const;
};

Bounds boundsOf(const Context& context, const Value& v);

/// a + b, a - b, a * b on the bounds; a side that would not fit is dropped.
Bounds add(const Bounds& a, const Bounds& b);
Bounds subtract(const Bounds& a, const Bounds& b);
/// A position made of two parts (`p = buf + n - k; p[i]` with `i < k`): their
/// largest values may exclude each other, so one is only taken with the other's
/// least, unless one of them is a constant.
Bounds together(const Bounds& a, const Bounds& b);
Bounds multiply(const Bounds& a, const Bounds& b);
/// a / d, rounded down, for a positive divisor.
Bounds divide(const Bounds& a, long long d);

/// `a + b`, `a - b`, `a * b` when the result fits.
std::optional<long long> combine(const std::string& op, std::optional<long long> a,
                                 std::optional<long long> b);

inline bool sameValue(const Value& a, const Value& b) {
  return a.kind == b.kind && a.id == b.id && a.bits == b.bits;
}

} // namespace kagami::engine
