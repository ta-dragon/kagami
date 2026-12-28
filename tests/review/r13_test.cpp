// R13: integer width / signedness and interval arithmetic (docs/review/0001).
#include "review/support.h"

#include "midend/int_type.h"

#include <climits>

KAGAMI_REVIEW_CASES(
    R13,
    Case{"int_max_plus_one", "c", "INTEGER_OVERFLOW", true,
         "int f(void){ int a=2147483647; int b=a+1; return b; }"},
    Case{"unsigned_wrap_is_defined", "c", "INTEGER_OVERFLOW", false,
         "unsigned f(void){ unsigned a=4294967295u; unsigned b=a+1u; return b; }"},
    Case{"explicit_unsigned_cast", "c", "TRUNCATED_CONVERSION", false,
         "unsigned f(void){ unsigned n=(unsigned)-1; return n; }"},
    Case{"typedef_unsigned_short", "c", "TRUNCATED_CONVERSION", false,
         "typedef unsigned short ush;\nush f(void){ ush n=(ush)0xffff; return n; }"},
    Case{"unknown_range_is_not_evidence", "c", "INTEGER_OVERFLOW|SHIFT_PROBLEM", false,
         "int f(int n,int k){ int i=0; while(n--) i++; for(;k>0;k--) i--; int b=19-i; return "
         "b+(1<<((8-k)&7)); }"},
    Case{"real_truncation", "c", "TRUNCATED_CONVERSION", true, // control
         "char f(void){ int a=300; char c=(char)a; return c; }"},
    Case{"real_truncation_of_literal", "c", "TRUNCATED_CONVERSION", true,
         "char f(void){ char c=(char)300; return c; }"},
    // cJSON.c:756 reduced: a plain re-assignment made the variable "full
    // range", and `utf8_length - 1` was reported as a certain overflow.
    Case{"cjson_reassigned_length", "c", "INTEGER_OVERFLOW", false,
         "int f(unsigned long cp){ unsigned char len=0; unsigned char pos=0; if(cp<128) len=1; "
         "else len=4; for(pos=(unsigned char)(len-1); pos>0; pos--) cp>>=6; return (int)cp; }"},
    Case{"reassigned_int", "c", "INTEGER_OVERFLOW", false,
         "int f(void){ int n=0; n=4; int p=n-1; return p; }"},
    Case{"branch_values_are_joined", "c", "INTEGER_OVERFLOW", true,
         "int f(int c){ int a=0; if(c) a=2147483647; int b=a+1; return b; }"},
    Case{"loop_modified_is_unknown", "c", "DIV_BY_ZERO", false,
         "int f(int n){ int d=0; while(n--) d++; int q=0; if(d) q=100/d; return q; }"},
    Case{"compound_overflow", "c", "INTEGER_OVERFLOW", true,
         "int f(void){ int a=2147483647; a+=1; return a; }"},
    Case{"int_min_divided_by_minus_one", "c", "INTEGER_OVERFLOW", true,
         "int f(void){ int a=-2147483647-1; int b=a/-1; return b; }"},
    Case{"unsigned_short_promotes_to_int", "c", "INTEGER_OVERFLOW", true,
         "int f(void){ unsigned short a=65535; int b=a*a; return b; }"},
    Case{"shift_by_promoted_width", "c", "SHIFT_PROBLEM", true,
         "int f(void){ char c=1; int n=32; return c<<n; }"},
    Case{"shift_within_long_long", "c", "SHIFT_PROBLEM", false,
         "long long f(void){ long long a=1; int n=40; return a<<n; }"});

TEST(R13, ModuloOfDivisorIntervalIsSound) {
  midend::IntRange a, b;
  a.valid = b.valid = true;
  a.lo = 0;
  a.hi = 100;
  b.lo = 2;
  b.hi = 10;
  EXPECT_TRUE(midend::rangeMod(a, b).range.contains(9)) << "9 % 10 == 9";
}

// The frontend reads a literal defined by a macro in another file from the
// wrong tokens (as 0). Such a value is unknown, not evidence.
TEST(R13, MacroLiteralFromHeaderIsNotEvidence) {
  TempDir tmp;
  tmp.write("h.h", "#define THREE 3\n");
  const std::string file = tmp.write(
      "m.c", "#include \"h.h\"\nint f(int n){ int a = (n + THREE - 1) / THREE; return a; }\n");
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(file);
  ASSERT_TRUE(parsed.ok) << parsed.error;
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  for (const auto& r : analysis::runAnalysis(parsed.tu, registry).results)
    for (const auto& d : r.defects)
      EXPECT_NE(d.checker.name, "DIV_BY_ZERO") << d.function;
}

// A dependent `auto` is its own canonical type: type resolution must end.
TEST(R13, SelfReferentialTypeSugarTerminates) {
  const auto defects = analyzeSource(
      "template<class T> int f(T t){ auto a = t; auto b = a + 1; int n = (char)b; return n; }\n",
      "cpp");
  EXPECT_TRUE(std::none_of(defects.begin(), defects.end(),
                           [](const auto& d) { return d.checker.name == "INTEGER_OVERFLOW"; }));
}

namespace {

using midend::IntRange;

IntRange interval(long long lo, long long hi) { return IntRange{true, lo, hi}; }

} // namespace

// Done criterion: for every interval pair in [-8, 8] the result of + - * / %
// contains every value computed for its members.
TEST(R13, IntervalArithmeticIsSoundExhaustively) {
  std::vector<IntRange> all;
  for (long long lo = -8; lo <= 8; ++lo)
    for (long long hi = lo; hi <= 8; ++hi)
      all.push_back(interval(lo, hi));
  for (const char* op : {"+", "-", "*", "/", "%"}) {
    const std::string o = op;
    for (const IntRange& a : all) {
      for (const IntRange& b : all) {
        const IntRange r = midend::rangeBinaryOp(o, a, b).range;
        for (long long x = a.lo; x <= a.hi; ++x) {
          for (long long y = b.lo; y <= b.hi; ++y) {
            if ((o == "/" || o == "%") && y == 0)
              continue;
            const long long v = o == "+"   ? x + y
                                : o == "-" ? x - y
                                : o == "*" ? x * y
                                : o == "/" ? x / y
                                           : x % y;
            ASSERT_TRUE(r.contains(v)) << x << o << y << " = " << v << " not in " << r.toString()
                                       << " from " << a.toString() << o << b.toString();
          }
        }
      }
    }
  }
}

// Done criterion: boundary values of 8/16/32/64-bit signed and unsigned types.
TEST(R13, TypeBoundaries) {
  using midend::IntType;
  for (unsigned width : {8u, 16u, 32u, 64u}) {
    for (bool isSigned : {true, false}) {
      SCOPED_TRACE(std::to_string(width) + (isSigned ? " signed" : " unsigned"));
      const IntType t{width, isSigned, false};
      const IntRange tr = midend::typeRange(t);
      const long long max =
          width == 64 ? (isSigned ? LLONG_MAX : -1LL) : (1LL << (isSigned ? width - 1 : width)) - 1;
      const long long min = !isSigned ? 0 : width == 64 ? LLONG_MIN : -(1LL << (width - 1));
      EXPECT_EQ(tr.lo, min);
      EXPECT_EQ(tr.hi, width == 64 ? LLONG_MAX : max);
      EXPECT_EQ(midend::normalizeInt(static_cast<unsigned long long>(max), t), max);
      EXPECT_EQ(midend::normalizeInt(static_cast<unsigned long long>(min), t), min);
      EXPECT_EQ(midend::normalizeInt(static_cast<unsigned long long>(max) + 1, t), min);
      EXPECT_EQ(midend::normalizeInt(static_cast<unsigned long long>(min) - 1, t), max);

      // Arithmetic happens in the promoted type: 8 and 16 bit never overflow
      // on +1, 32 and 64 bit signed do, unsigned wraps.
      const IntType one{32, true, false};
      const auto sum = midend::foldBinary("+", max, t, 1, one);
      if (width < 32) {
        ASSERT_TRUE(sum.value);
        EXPECT_EQ(*sum.value, max + 1);
      } else if (isSigned) {
        EXPECT_TRUE(sum.overflow);
        EXPECT_FALSE(sum.value);
      } else {
        ASSERT_TRUE(sum.value);
        EXPECT_EQ(*sum.value, 0);
      }
      const bool undefinedAtMin = isSigned && width >= 32;
      EXPECT_EQ(midend::foldBinary("/", min, t, -1, one).overflow, undefinedAtMin);
      EXPECT_EQ(midend::foldBinary("%", min, t, -1, one).overflow, undefinedAtMin);
      EXPECT_EQ(midend::foldUnary("-", min, t).overflow, undefinedAtMin);
      EXPECT_FALSE(midend::foldBinary("<<", 1, t, 64, one).value);
      EXPECT_FALSE(midend::foldBinary("<<", 1, t, -1, one).value);

      const midend::TypedRange top{t, interval(tr.hi, tr.hi)};
      const midend::TypedRange unit{one, interval(1, 1)};
      EXPECT_EQ(midend::binaryRange("+", top, unit).overflow, isSigned && width >= 32);
      // Unknown operands are never evidence.
      EXPECT_FALSE(midend::binaryRange("+", std::nullopt, unit).overflow);
      EXPECT_FALSE(midend::binaryRange("+", std::nullopt, unit).value);
    }
  }
}

TEST(R13, ModuloAndDivisionAtTheSignedMinimum) {
  const IntRange min = interval(LLONG_MIN, LLONG_MIN);
  const IntRange minusOne = interval(-1, -1);
  EXPECT_TRUE(midend::rangeDiv(min, minusOne).overflow);
  EXPECT_TRUE(midend::rangeMod(min, minusOne).overflow);
  EXPECT_TRUE(midend::rangeMod(interval(0, LLONG_MAX), min).range.contains(LLONG_MAX));
}

// Values written behind the walker's back are unknown, not stale.
KAGAMI_REVIEW_CASES(
    R13Writes,
    Case{"out_param_by_reference", "cpp", "INTEGER_OVERFLOW", false,
         "void get(int& r);\nint f(){ int n=2147483647; get(n); int q=n+1; return q; }"},
    Case{"reference_alias", "cpp", "INTEGER_OVERFLOW", false,
         "int f(){ int n=2147483647; int& r=n; n=2147483647; r=5; int q=n+1; return q; }"},
    Case{"write_through_pointer", "c", "INTEGER_OVERFLOW", false,
         "int f(void){ int n; int *p=&n; n=2147483647; *p=4; int q=n+1; return q; }"},
    Case{"lambda_capture", "cpp", "INTEGER_OVERFLOW", false,
         "int f(){ int n=0; auto g=[&n]{ n=5; }; n=2147483647; g(); int q=n+1; return q; }"},
    Case{"range_for_modifies", "cpp", "INTEGER_OVERFLOW", false,
         "int f(){ int a[2]={1,2}; int n=2147483647; for(int v:a) n=v; int q=n+1; return q; }"},
    Case{"handler_sees_partial_body", "cpp", "INTEGER_OVERFLOW", false,
         "void g();\nint f(){ int n=2147483647; try { n=5; g(); } "
         "catch(...) { int q=n+1; return q; } return n; }"},
    Case{"conditional_arm_write", "c", "INTEGER_OVERFLOW", false,
         "int f(int c){ int n=2147483647; c ? (n=5) : (n=6); int q=n+1; return q; }"},
    Case{"nonzero_branch", "c", "DIV_BY_ZERO", false,
         "int f(int c){ int d=0; if(c) d=4; int x=0; if(d!=0) x=1/d; return x; }"},
    Case{"zero_branch", "c", "DIV_BY_ZERO", true,
         "int f(int c){ int d=0; if(c) d=4; int x=0; if(!d) x=1/d; return x; }"},
    Case{"after_dead_branch", "c", "DIV_BY_ZERO", true,
         "int f(void){ int d=0; if(d) d=4; int x=1/d; return x; }"},
    Case{"global_keeps_direct_store", "c", "INTEGER_OVERFLOW", true,
         "int g;\nint f(void){ g=2147483647; int q=g+1; return q; }"},
    Case{"if_with_init", "cpp", "INTEGER_OVERFLOW", true,
         "int f(int k){ int n=1; if(int j=k; j==0) n=2147483647; else n=2147483647; "
         "int q=n+1; return q; }"});
