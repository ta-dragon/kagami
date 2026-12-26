// tests/range_test.cpp — interval lattice (T-18).
//
// Spec trace: docs/spec/02-architecture.md §4; impl 0003 T-18.
// Table-driven: join / meet / widen convergence.

#include "midend/range.h"

#include <climits>
#include <gtest/gtest.h>

#include <vector>

using namespace kagami::midend;

namespace {

constexpr long long kMin = LLONG_MIN;
constexpr long long kMax = LLONG_MAX;

IntRange iv(bool valid, long long lo, long long hi) {
  IntRange r;
  r.valid = valid;
  r.lo = lo;
  r.hi = hi;
  return r;
}

} // namespace

TEST(Range, Constructors) {
  EXPECT_TRUE(rangeEmpty().isEmpty());
  EXPECT_TRUE(rangeOf(5).contains(5));
  EXPECT_FALSE(rangeOf(5).contains(4));
  EXPECT_FALSE(rangeEmpty().contains(0));
  EXPECT_TRUE(rangeFull().isFull());
  EXPECT_TRUE(rangeFull().contains(0));
  EXPECT_TRUE(rangeFull().contains(kMin));
  EXPECT_TRUE(rangeFull().contains(kMax));

  // toString.
  EXPECT_EQ(rangeEmpty().toString(), "bottom");
  EXPECT_EQ(rangeOf(5).toString(), "[5, 5]");
  EXPECT_EQ(iv(true, 1, 9).toString(), "[1, 9]");

  // operator==.
  EXPECT_EQ(rangeOf(5), rangeOf(5));
  EXPECT_NE(rangeOf(5), rangeOf(6));
  EXPECT_NE(rangeEmpty(), rangeOf(0));
  EXPECT_EQ(rangeEmpty(), rangeEmpty());
}

TEST(Range, JoinTable) {
  struct Case {
    IntRange a, b, want;
  };
  const std::vector<Case> cases = {
      // Overlapping.
      {iv(true, 1, 5), iv(true, 3, 9), iv(true, 1, 9)},
      // Disjoint → hull spans the gap.
      {iv(true, 1, 2), iv(true, 8, 9), iv(true, 1, 9)},
      // Nested.
      {iv(true, 1, 10), iv(true, 4, 6), iv(true, 1, 10)},
      // Identical.
      {iv(true, 3, 3), iv(true, 3, 3), iv(true, 3, 3)},
      // Bottom identities.
      {rangeEmpty(), iv(true, 2, 3), iv(true, 2, 3)},
      {iv(true, 2, 3), rangeEmpty(), iv(true, 2, 3)},
      {rangeEmpty(), rangeEmpty(), rangeEmpty()},
      // Touching endpoints.
      {iv(true, 1, 5), iv(true, 5, 9), iv(true, 1, 9)},
      // Full absorbs.
      {iv(true, 1, 2), rangeFull(), rangeFull()},
  };
  for (size_t i = 0; i < cases.size(); ++i) {
    EXPECT_EQ(joinRange(cases[i].a, cases[i].b), cases[i].want) << "case " << i;
    EXPECT_EQ(joinRange(cases[i].b, cases[i].a), cases[i].want) << "case " << i << " (sym)";
  }
}

TEST(Range, MeetTable) {
  struct Case {
    IntRange a, b, want;
  };
  const std::vector<Case> cases = {
      // Overlapping.
      {iv(true, 1, 5), iv(true, 3, 9), iv(true, 3, 5)},
      // Disjoint → bottom.
      {iv(true, 1, 2), iv(true, 8, 9), rangeEmpty()},
      // Nested → inner.
      {iv(true, 1, 10), iv(true, 4, 6), iv(true, 4, 6)},
      // Identical.
      {iv(true, 3, 3), iv(true, 3, 3), iv(true, 3, 3)},
      // Touching at one point.
      {iv(true, 1, 5), iv(true, 5, 9), iv(true, 5, 5)},
      // Adjacent (gap) → bottom.
      {iv(true, 1, 4), iv(true, 5, 9), rangeEmpty()},
      // Bottom annihilates.
      {rangeEmpty(), iv(true, 2, 3), rangeEmpty()},
      {iv(true, 2, 3), rangeEmpty(), rangeEmpty()},
      // Full is identity.
      {rangeFull(), iv(true, 2, 3), iv(true, 2, 3)},
  };
  for (size_t i = 0; i < cases.size(); ++i) {
    EXPECT_EQ(meetRange(cases[i].a, cases[i].b), cases[i].want) << "case " << i;
    EXPECT_EQ(meetRange(cases[i].b, cases[i].a), cases[i].want) << "case " << i << " (sym)";
  }
}

TEST(Range, WidenConvergence) {
  // Rising upper bound: [0,0] widen [0,10] → [0, +∞]; stable after.
  IntRange p = rangeOf(0);
  IntRange c1 = iv(true, 0, 10);
  IntRange w1 = widenRange(p, c1);
  EXPECT_EQ(w1.lo, 0);
  EXPECT_EQ(w1.hi, kMax);
  EXPECT_EQ(widenRange(w1, c1), w1); // converged

  // Falling lower bound: [5,5] widen [2,5] → [-∞, 5]; stable.
  IntRange p2 = rangeOf(5);
  IntRange c2 = iv(true, 2, 5);
  IntRange w2 = widenRange(p2, c2);
  EXPECT_EQ(w2.lo, kMin);
  EXPECT_EQ(w2.hi, 5);
  EXPECT_EQ(widenRange(w2, c2), w2);

  // Both directions at once.
  IntRange p3 = rangeOf(7);
  IntRange c3 = iv(true, 1, 99);
  IntRange w3 = widenRange(p3, c3);
  EXPECT_EQ(w3.lo, kMin);
  EXPECT_EQ(w3.hi, kMax);
  EXPECT_EQ(widenRange(w3, c3), w3);

  // Unchanged cur → stable prev (no spurious widening).
  IntRange w4 = widenRange(p, iv(true, 0, 0));
  EXPECT_EQ(w4, p);

  // Bottom handling.
  EXPECT_EQ(widenRange(rangeEmpty(), c1), c1);
  EXPECT_EQ(widenRange(p, rangeEmpty()), p);

  // Already-infinite bound stays infinite.
  IntRange w5 = widenRange(w2, iv(true, 3, 5));
  EXPECT_EQ(w5.lo, kMin);
  EXPECT_EQ(w5.hi, 5);
}

TEST(Range, LatticeLaws) {
  // A few spot checks of join/meet laws over a small grid.
  const std::vector<IntRange> grid = {
      rangeEmpty(),   rangeOf(0),      iv(true, 1, 5), iv(true, 3, 9),
      iv(true, 8, 9), iv(true, -4, 4), rangeFull(),
  };
  for (const IntRange& a : grid) {
    for (const IntRange& b : grid) {
      IntRange j = joinRange(a, b);
      IntRange m = meetRange(a, b);
      // join is the hull: both contained, meet contains neither alone.
      if (!m.isEmpty()) {
        EXPECT_TRUE(j.contains(m.lo));
        EXPECT_TRUE(j.contains(m.hi));
      }
      if (!a.isEmpty())
        EXPECT_TRUE(j.contains(a.lo) || m == a);
      // Commutativity.
      EXPECT_EQ(j, joinRange(b, a));
      EXPECT_EQ(m, meetRange(b, a));
      // Idempotence.
      EXPECT_EQ(joinRange(a, a), a);
      EXPECT_EQ(meetRange(a, a), a);
      // Widen from bottom is the value itself.
      if (a.isEmpty())
        EXPECT_EQ(widenRange(a, b), b);
    }
  }
}
// ---------------------------------------------------------------------------
// T-19: interval arithmetic (Range.Propagate)
// ---------------------------------------------------------------------------

TEST(Range, AddTable) {
  struct Case {
    IntRange a, b;
    IntRange want;
    bool ovf;
  };
  const std::vector<Case> cases = {
      {iv(true, 0, 10), iv(true, 1, 5), iv(true, 1, 15), false},
      {iv(true, -5, -1), iv(true, 3, 3), iv(true, -2, 2), false},
      {iv(true, 1, 2), iv(true, 8, 9), iv(true, 9, 11), false},
      {rangeEmpty(), iv(true, 1, 2), rangeEmpty(), false},
      {iv(true, 1, 2), rangeEmpty(), rangeEmpty(), false},
      // Overflow at the top: [kMax-2, kMax] + [1, 5].
      {iv(true, kMax - 2, kMax), iv(true, 1, 5), iv(true, kMax - 1, kMax), true},
      // Overflow at the bottom.
      {iv(true, kMin, kMin + 2), iv(true, -5, -1), iv(true, kMin, kMin + 1), true},
  };
  for (size_t i = 0; i < cases.size(); ++i) {
    RangeArith r = rangeAdd(cases[i].a, cases[i].b);
    EXPECT_EQ(r.range, cases[i].want) << "case " << i;
    EXPECT_EQ(r.overflow, cases[i].ovf) << "case " << i;
  }
}

TEST(Range, SubMulTable) {
  // Subtraction.
  EXPECT_EQ(rangeSub(iv(true, 1, 10), iv(true, 2, 4)).range, iv(true, -3, 8));
  EXPECT_FALSE(rangeSub(iv(true, 1, 10), iv(true, 2, 4)).overflow);
  RangeArith sv = rangeSub(iv(true, kMin, 0), iv(true, 0, 1));
  EXPECT_TRUE(sv.overflow); // kMin - 1

  // Multiplication.
  EXPECT_EQ(rangeMul(iv(true, 2, 6), iv(true, 3, 4)).range, iv(true, 6, 24));
  EXPECT_FALSE(rangeMul(iv(true, 2, 6), iv(true, 3, 4)).overflow);
  // Mixed signs: corners matter.
  EXPECT_EQ(rangeMul(iv(true, -3, 3), iv(true, -2, 2)).range, iv(true, -6, 6));
  // Overflow: 2^40 * 2^40 = 2^80.
  RangeArith mv = rangeMul(iv(true, 1LL << 40, 1LL << 40), iv(true, 1LL << 40, 1LL << 40));
  EXPECT_TRUE(mv.overflow);
  EXPECT_EQ(mv.range.hi, kMax);
  // Bottom propagation.
  EXPECT_TRUE(rangeMul(rangeEmpty(), iv(true, 2, 3)).range.isEmpty());
}

TEST(Range, DivModTable) {
  // Exact divisor.
  EXPECT_EQ(rangeDiv(iv(true, 6, 10), iv(true, 2, 2)).range, iv(true, 3, 5));
  // Mixed-sign dividend, positive divisor: corners.
  EXPECT_EQ(rangeDiv(iv(true, -7, 7), iv(true, 2, 3)).range, iv(true, -3, 3));
  // Divisor containing zero → sound full.
  EXPECT_TRUE(rangeDiv(iv(true, 6, 10), iv(true, -2, 2)).range.isFull());
  // Modulus: sound bound |a % b| ≤ min(|b|-1, |a|).
  EXPECT_EQ(rangeMod(iv(true, 7, 7), iv(true, 2, 2)).range, iv(true, 0, 1));
  EXPECT_EQ(rangeMod(iv(true, 0, 10), iv(true, 3, 3)).range, iv(true, 0, 2));
  EXPECT_EQ(rangeMod(iv(true, -10, 10), iv(true, 3, 3)).range, iv(true, -2, 2));
  // Divisor with zero → full.
  EXPECT_TRUE(rangeMod(iv(true, 0, 10), iv(true, 0, 3)).range.isFull());
}

TEST(Range, UnaryAndDispatch) {
  // Negation.
  RangeArith r = rangeUnary("-", iv(true, 1, 10));
  EXPECT_EQ(r.range, iv(true, -10, -1));
  EXPECT_FALSE(r.overflow);
  EXPECT_TRUE(rangeUnary("-", iv(true, kMin, 0)).overflow);
  // ~ and ! → full.
  EXPECT_TRUE(rangeUnary("~", iv(true, 1, 10)).range.isFull());
  EXPECT_TRUE(rangeUnary("!", iv(true, 1, 10)).range.isFull());

  // Dispatch.
  EXPECT_EQ(rangeBinaryOp("+", iv(true, 1, 2), iv(true, 3, 3)).range, iv(true, 4, 5));
  EXPECT_EQ(rangeBinaryOp("-", iv(true, 1, 2), iv(true, 3, 3)).range, iv(true, -2, -1));
  EXPECT_TRUE(rangeBinaryOp("&", iv(true, 1, 15), iv(true, 8, 12)).range.isFull());
  EXPECT_TRUE(rangeBinaryOp("<<", iv(true, 1, 2), iv(true, 3, 3)).range.isFull());
  EXPECT_TRUE(rangeBinaryOp("+", rangeEmpty(), iv(true, 1, 2)).range.isEmpty());
}
