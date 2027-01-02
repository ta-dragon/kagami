// src/kagami/midend/int_type.h — C integer types and width-aware arithmetic
// (review R13 / R24). No function here has host undefined behaviour.
//
// Constant representation: a value of type T is held in a long long that is
// T's bit pattern sign-extended (signed T) or zero-extended (unsigned T);
// 64-bit unsigned values above LLONG_MAX therefore read as negative.
//
// Interval representation: midend::IntRange holds mathematical values. An
// unknown value is std::nullopt — never the full interval. 64-bit unsigned
// intervals are limited to [0, LLONG_MAX]; anything beyond is unknown.

#pragma once

#include "ir/ir.h"
#include "midend/range.h"

#include <cstdint>
#include <optional>
#include <string>

namespace kagami::midend {

struct IntType {
  unsigned width = 32; ///< 1..64 bits
  bool isSigned = true;
  bool isBool = false;

  friend bool operator==(const IntType&, const IntType&) = default;
};

/// Integer type of an IR type, from its canonical facts;
/// nullopt for non-integer (or unsupported, e.g. 128-bit) types. This is the
/// single place that reads type information from the IR.
std::optional<IntType> intTypeOf(const ir::Type* type);
std::optional<IntType> intTypeOf(const ir::Node& node);

/// Value of an IntegerLiteral node as clang evaluated it, or nullopt.
std::optional<long long> literalValue(const ir::Node& literal);

/// Integer promotion.
IntType promoteType(IntType t);
/// Usual arithmetic conversions (operands are promoted first).
IntType commonType(IntType a, IntType b);

/// Convert a bit pattern to type t (modular; bool → 0/1).
long long normalizeInt(std::uint64_t bits, IntType t);

struct FoldResult {
  std::optional<long long> value; ///< nullopt: undefined or unsupported
  IntType type;                   ///< result type
  bool overflow = false;          ///< signed overflow (undefined behaviour)
};

/// Constant folding with promotions and usual arithmetic conversions.
FoldResult foldBinary(const std::string& op, long long a, IntType ta, long long b, IntType tb);
/// Unary - + ~ !.
FoldResult foldUnary(const std::string& op, long long a, IntType ta);

/// A known interval of a typed value.
struct TypedRange {
  IntType type;
  IntRange range;
};

/// Value range of a type (64-bit unsigned: [0, LLONG_MAX]).
IntRange typeRange(IntType t);
bool fitsType(const IntRange& r, IntType t);
/// Conversion to type `to`; nullopt when the result is not one interval.
std::optional<TypedRange> convertRange(const TypedRange& v, IntType to);

struct RangeResult {
  std::optional<TypedRange> value; ///< nullopt: unknown
  IntRange exact;                  ///< unconverted result (when overflow)
  bool overflow = false;           ///< signed overflow possible from known operands
};

/// Interval arithmetic in the C result type. An unknown operand gives an
/// unknown result and never an overflow.
RangeResult binaryRange(const std::string& op, const std::optional<TypedRange>& a,
                        const std::optional<TypedRange>& b);
/// The largest `a | b` (also `a ^ b`) of 0 <= a <= x and 0 <= b <= y.
long long largestUnion(long long x, long long y);
RangeResult unaryRange(const std::string& op, const std::optional<TypedRange>& a);

} // namespace kagami::midend
