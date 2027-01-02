// T-106: ranges of bit operations, and the log of what the engine could not
// decide (`analyze --engine-log`).

#include "midend/int_type.h"
#include <algorithm>

#include <gtest/gtest.h>

namespace kagami::midend {
namespace {

constexpr IntType kU8{8, false, false}, kI32{32, true, false}, kU32{32, false, false},
    kU64{64, false, false};

TypedRange range(IntType t, long long lo, long long hi) { return {t, IntRange{true, lo, hi}}; }

TEST(T106Bits, LargestUnionIsExact) {
  for (long long x = 0; x < 40; ++x) {
    for (long long y = 0; y < 40; ++y) {
      long long either = 0, one = 0;
      for (long long a = 0; a <= x; ++a) {
        for (long long b = 0; b <= y; ++b) {
          either = std::max(either, a | b);
          one = std::max(one, a ^ b);
        }
      }
      EXPECT_EQ(largestUnion(x, y), either) << x << " " << y;
      EXPECT_EQ(largestUnion(x, y), one) << x << " " << y;
    }
  }
}

/// Every result of the operation lies in the range given for it.
TEST(T106Bits, RangesHoldEveryResult) {
  for (const char* op : {"&", "|", "^", "<<", ">>"}) {
    const bool shift = op[0] == '<' || op[0] == '>';
    for (long long lo = -6; lo < 6; ++lo) {
      for (long long hi = lo; hi < 9; ++hi) {
        for (long long from = shift ? 0 : -3; from < 4; ++from) {
          const long long to = from + 3;
          const auto r = binaryRange(op, range(kI32, lo, hi), range(kI32, from, to));
          if (!r.value)
            continue;
          for (long long a = lo; a <= hi; ++a) {
            for (long long b = from; b <= to; ++b) {
              const auto v = foldBinary(op, a, kI32, b, kI32);
              ASSERT_TRUE(v.value) << op << a << " " << b;
              EXPECT_TRUE(r.value->range.contains(*v.value)) << a << op << b;
            }
          }
        }
      }
    }
  }
}

TEST(T106Bits, BytesPutTogether) {
  const auto high = binaryRange("<<", range(kU8, 0, 255), range(kI32, 8, 8));
  ASSERT_TRUE(high.value);
  EXPECT_EQ(high.value->range.hi, 0xff00);
  const auto both = binaryRange("|", high.value, range(kU8, 0, 255));
  ASSERT_TRUE(both.value);
  EXPECT_EQ(both.value->range.hi, 0xffff);
  const auto half = binaryRange(">>", range(kU8, 0, 255), range(kI32, 4, 4));
  ASSERT_TRUE(half.value);
  EXPECT_EQ(half.value->range.hi, 15);
}

TEST(T106Bits, UnknownStaysUnknown) {
  // May be above LLONG_MAX: no upper limit to speak of.
  const TypedRange open = {kU64, typeRange(kU64)};
  EXPECT_FALSE(binaryRange("|", open, range(kU64, 0, 1)).value);
  EXPECT_FALSE(binaryRange("|", range(kI32, -1, 3), range(kI32, 0, 3)).value);
  EXPECT_FALSE(binaryRange("<<", range(kI32, 0, 1 << 20), range(kI32, 0, 20)).value);
  EXPECT_FALSE(binaryRange(">>", range(kI32, 0, 8), range(kI32, 0, 40)).value);
  const auto masked = binaryRange("&", range(kI32, -5, 100), range(kI32, 15, 15));
  ASSERT_TRUE(masked.value);
  EXPECT_EQ(masked.value->range.lo, 0);
  EXPECT_EQ(masked.value->range.hi, 15);
}

} // namespace
} // namespace kagami::midend
