// R24: the symbolic executor crashes and computes wrong values (docs/review/0001).
#include "review/support.h"

#ifdef _MSC_VER
#include <__msvc_int128.hpp>
#endif

#include <climits>
#include <random>

namespace {
std::string finalValue(const std::string& src, const std::string& var) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", src));
  std::map<std::string, const ir::Node*> fns;
  for (auto* n : ir::collectFunctions(parsed.tu))
    fns[n->name] = n;
  auto* fn = ir::findDecl(parsed.tu, "f");
  if (!fn)
    return "no f";
  auto cfg = midend::buildCfg(fn);
  analysis::AnalysisBudget b;
  engine::ExecutorOptions o;
  o.interproc = &fns;
  const auto r = engine::executeFunction(*cfg, *fn, b, o);
  const auto it = r.finalState.find(var);
  if (it == r.finalState.end())
    return "unset";
  return it->second.isConst() ? std::to_string(it->second.constVal) : it->second.expr;
}
} // namespace

TEST(R24, CompoundAssignmentUsesTheOldValue) {
  EXPECT_EQ(finalValue("int f(void){ int x=1; x+=2; return x; }\n", "x"), "3");
}
TEST(R24, ArgumentsAreEvaluatedInTheCaller) {
  EXPECT_EQ(
      finalValue("int g(int a){ return a+1; }\nint f(void){ int z=5; int r=g(z); return r; }\n",
                 "r"),
      "6");
}
TEST(R24, MinDividedByMinusOneDoesNotCrash) {
  const auto v =
      finalValue("long long f(void){ long long x=-9223372036854775807LL; x=x-1; long long "
                 "y=x/-1; return y; }\n",
                 "y");
  EXPECT_NE(v, "no f");
}
TEST(R24, ImplicitThisDoesNotCrash) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed =
      fe.parse(t.write("a.cpp", "struct A{ int v; int f(){ v=1; int x=v; return x; } };\n"));
  for (auto* fn : ir::collectFunctions(parsed.tu)) {
    auto cfg = midend::buildCfg(fn);
    ASSERT_TRUE(cfg);
    analysis::AnalysisBudget b;
    engine::executeFunction(*cfg, *fn, b);
  }
}

// Executor part of the R34 test: no function of the seed corpus may crash it.
TEST(R24, ExecutorSurvivesTheSeedCorpus) {
  for (const char* dir : {"/fuzz", "/broken.c", "/cpp17.cpp", "/c_basic.c"}) {
    const fs::path root = std::string(KAGAMI_SAMPLES_DIR) + dir;
    std::vector<fs::path> files;
    if (fs::is_directory(root)) {
      for (const auto& e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file())
          files.push_back(e.path());
    } else {
      files.push_back(root);
    }
    for (const auto& f : files) {
      SCOPED_TRACE(f.generic_string());
      frontend::ClangFrontend fe;
      auto parsed = fe.parse(f.generic_string());
      if (!parsed.ok)
        continue;
      std::map<std::string, const ir::Node*> fns;
      for (auto* fn : ir::collectFunctions(parsed.tu))
        fns[fn->name] = fn;
      for (auto* fn : ir::collectFunctions(parsed.tu)) {
        if (auto cfg = midend::buildCfg(fn)) {
          engine::ExecutorOptions o;
          o.interproc = &fns;
          analysis::AnalysisBudget b = analysis::budgetForLevel(analysis::CheckLevel::Fast);
          engine::executeFunction(*cfg, *fn, b, o);
          analysis::AnalysisBudget b2 = analysis::budgetForLevel(analysis::CheckLevel::Fast);
          engine::executeFunction(*cfg, *fn, b2);
        }
      }
    }
  }
}

TEST(R24, CompoundAndIncrementOnImplicitThis) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(
      t.write("a.cpp", "struct A{ int v; int f(){ v=1; v+=2; v++; int x=v; this->v=10; int y=v; "
                       "return x+y; } };\n"));
  bool seen = false;
  for (auto* fn : ir::collectFunctions(parsed.tu)) {
    if (fn->name != "f")
      continue;
    auto cfg = midend::buildCfg(fn);
    ASSERT_TRUE(cfg);
    analysis::AnalysisBudget b;
    const auto r = engine::executeFunction(*cfg, *fn, b);
    ASSERT_TRUE(r.finalState.count("return"));
    EXPECT_EQ(r.finalState.at("return").expr, "14");
    seen = true;
  }
  EXPECT_TRUE(seen);
}

TEST(R24, CompoundAssignmentToAHeapFieldUsesTheOldValue) {
  EXPECT_EQ(finalValue("struct S{ int v; }; void *malloc(unsigned long long);\n"
                       "int f(void){ struct S *p = malloc(sizeof(struct S)); p->v = 1; "
                       "p->v += 2; int r = p->v; return r; }\n",
                       "r"),
            "3");
}

TEST(R24, ValuesFollowTheDeclaredType) {
  EXPECT_EQ(finalValue("int f(void){ unsigned char c=250; c+=10; return c; }\n", "c"), "4");
  EXPECT_EQ(finalValue("int f(void){ int x=(char)300; return x; }\n", "x"), "44");
  EXPECT_EQ(finalValue("int f(void){ int x=-1; int y = x < 1u; return y; }\n", "y"), "0");
  EXPECT_EQ(finalValue("int g(int a){ a+=1; return a; }\n"
                       "int f(void){ int r=g(1); return r; }\n",
                       "r"),
            "2"); // the executor follows g since T-79
}

// ---------------------------------------------------------------------------
// Differential test: random constant expressions, evaluated here with 128-bit
// arithmetic and compared with the executor.
// ---------------------------------------------------------------------------
namespace {

#ifdef _MSC_VER
using Wide = std::_Signed128;
#else
using Wide = __int128;
#endif

struct CType {
  const char* name;
  const char* suffix; ///< literal suffix ("" for types spelled as casts)
  int width;
  bool isSigned;
  int rank;
};
constexpr CType kTypes[] = {
    {"int", "", 32, true, 3},
    {"unsigned", "u", 32, false, 3},
    {"long long", "LL", 64, true, 5},
    {"unsigned long long", "ULL", 64, false, 5},
    // cast-only types
    {"signed char", "", 8, true, 1},
    {"unsigned char", "", 8, false, 1},
    {"short", "", 16, true, 2},
    {"unsigned short", "", 16, false, 2},
};

Wide pow2(int n) { return Wide{1} << n; }
Wide maxOf(const CType& t) { return pow2(t.isSigned ? t.width - 1 : t.width) - Wide{1}; }
Wide minOf(const CType& t) { return t.isSigned ? Wide{0} - pow2(t.width - 1) : Wide{0}; }

/// Modular conversion (defined for unsigned targets; MSVC/clang for signed).
Wide wrap(Wide v, const CType& t) {
  Wide m = v % pow2(t.width);
  if (m < Wide{0})
    m += pow2(t.width);
  if (t.isSigned && m > maxOf(t))
    m -= pow2(t.width);
  return m;
}

CType promoted(const CType& t) { return t.width < 32 ? kTypes[0] : t; }

CType usual(const CType& x, const CType& y) {
  const CType a = promoted(x), b = promoted(y);
  if (a.isSigned == b.isSigned)
    return a.rank >= b.rank ? a : b;
  const CType u = a.isSigned ? b : a, s = a.isSigned ? a : b;
  if (u.rank >= s.rank)
    return u;
  return s; // long long holds every 32-bit unsigned value
}

struct Expr {
  std::string text;
  Wide value;
  CType type;
};

class Generator {
 public:
  explicit Generator(unsigned seed) : rng_(seed) {}

  /// nullopt: the expression has undefined behaviour and is discarded.
  std::optional<Expr> expr(int depth) {
    if (depth == 0 || pick(4) == 0)
      return literal();
    const int form = pick(10);
    if (form == 0)
      return unary(depth);
    if (form == 1)
      return cast(depth);
    return binary(depth);
  }

 private:
  int pick(int n) { return static_cast<int>(rng_() % static_cast<unsigned>(n)); }

  std::optional<Expr> literal() {
    const CType t = kTypes[pick(4)];
    const long long small[] = {0, 1, 2, 3, 7, 8, 31, 32, 63, 100, 255, 256, 65535, 65536};
    unsigned long long v = static_cast<unsigned long long>(small[pick(14)]);
    switch (pick(5)) {
    case 0:
      v = static_cast<unsigned long long>(maxOf(t));
      break;
    case 1:
      v = static_cast<unsigned long long>(maxOf(t) - Wide{pick(3)});
      break;
    case 2:
      v = rng_() % 100000u;
      break;
    default:
      break;
    }
    return Expr{std::to_string(v) + t.suffix, Wide{v}, t};
  }

  std::optional<Expr> unary(int depth) {
    auto a = expr(depth - 1);
    if (!a)
      return std::nullopt;
    const char ops[] = {'-', '~', '!'};
    const char op = ops[pick(3)];
    Expr out{std::string(1, op) + "(" + a->text + ")", Wide{0}, promoted(a->type)};
    if (op == '!') {
      out.type = kTypes[0];
      out.value = Wide{a->value == Wide{0} ? 1 : 0};
    } else if (op == '~') {
      out.value = wrap(Wide{-1} - a->value, out.type);
    } else {
      out.value = Wide{0} - a->value;
      if (out.type.isSigned && out.value > maxOf(out.type))
        return std::nullopt;
      out.value = wrap(out.value, out.type);
    }
    return out;
  }

  std::optional<Expr> cast(int depth) {
    auto a = expr(depth - 1);
    if (!a)
      return std::nullopt;
    const CType t = kTypes[pick(8)];
    return Expr{std::string("(") + t.name + ")(" + a->text + ")", wrap(a->value, t), t};
  }

  std::optional<Expr> binary(int depth) {
    auto a = expr(depth - 1);
    auto b = expr(depth - 1);
    if (!a || !b)
      return std::nullopt;
    static const char* kOps[] = {"+",  "-", "*", "/",  "%",  "&",  "|",  "^",  "<<",
                                 ">>", "<", ">", "<=", ">=", "==", "!=", "&&", "||"};
    const std::string op = kOps[pick(18)];
    Expr out{"(" + a->text + " " + op + " " + b->text + ")", Wide{0}, kTypes[0]};
    if (op == "&&" || op == "||") {
      const bool x = a->value != Wide{0}, y = b->value != Wide{0};
      out.value = Wide{(op == "&&" ? x && y : x || y) ? 1 : 0};
      return out;
    }
    if (op == "<<" || op == ">>") {
      out.type = promoted(a->type);
      if (b->value < Wide{0} || b->value >= Wide{out.type.width})
        return std::nullopt;
      const int n = static_cast<int>(static_cast<long long>(b->value));
      if (op == ">>") {
        out.value = a->value >> n; // arithmetic for negative signed values
        return out;
      }
      if (out.type.isSigned && (a->value < Wide{0} || a->value > (maxOf(out.type) >> n)))
        return std::nullopt;
      out.value = wrap(a->value << n, out.type);
      return out;
    }
    const CType ct = usual(a->type, b->type);
    const Wide x = wrap(a->value, ct), y = wrap(b->value, ct);
    if (op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=") {
      const bool r = op == "<"    ? x < y
                     : op == ">"  ? x > y
                     : op == "<=" ? x <= y
                     : op == ">=" ? x >= y
                     : op == "==" ? x == y
                                  : x != y;
      out.value = Wide{r ? 1 : 0};
      return out;
    }
    out.type = ct;
    Wide r{0};
    if (op == "/" || op == "%") {
      if (y == Wide{0})
        return std::nullopt;
      if (ct.isSigned && x == minOf(ct) && y == Wide{-1})
        return std::nullopt;
      r = op == "/" ? x / y : x % y;
    } else if (op == "&" || op == "|" || op == "^") {
      r = op == "&" ? x & y : op == "|" ? x | y : x ^ y;
    } else if (op == "*" && !ct.isSigned) {
      // 64 x 64 unsigned exceeds Wide: multiply modulo 2^64.
      r = Wide{static_cast<unsigned long long>(x) * static_cast<unsigned long long>(y)};
    } else {
      r = op == "+" ? x + y : op == "-" ? x - y : x * y;
    }
    if (ct.isSigned && (r < minOf(ct) || r > maxOf(ct)))
      return std::nullopt;
    out.value = wrap(r, ct);
    return out;
  }

  std::mt19937 rng_;
};

std::string render(const Expr& e) {
  if (e.value < Wide{0})
    return std::to_string(static_cast<long long>(e.value));
  return std::to_string(static_cast<unsigned long long>(e.value));
}

} // namespace

TEST(R24, ConstantsMatchAnIndependentEvaluator) {
  Generator gen(20261229u);
  std::vector<Expr> cases;
  while (cases.size() < 1500) {
    if (auto e = gen.expr(4))
      cases.push_back(*e);
  }
  std::string src;
  for (size_t i = 0; i < cases.size(); ++i)
    src += "void f" + std::to_string(i) + "(void){ " + cases[i].type.name +
           " r = " + cases[i].text + "; (void)r; }\n";

  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("d.c", src));
  ASSERT_TRUE(parsed.ok) << parsed.error;
  std::map<std::string, const ir::Node*> fns;
  for (auto* n : ir::collectFunctions(parsed.tu))
    fns[n->name] = n;

  size_t compared = 0;
  int failures = 0;
  for (size_t i = 0; i < cases.size(); ++i) {
    const ir::Node* fn = fns["f" + std::to_string(i)];
    ASSERT_TRUE(fn);
    auto cfg = midend::buildCfg(const_cast<ir::Node*>(fn));
    ASSERT_TRUE(cfg);
    analysis::AnalysisBudget b;
    const auto r = engine::executeFunction(*cfg, *fn, b);
    const auto it = r.finalState.find("r");
    ASSERT_TRUE(it != r.finalState.end()) << cases[i].text;
    ++compared;
    if (!it->second.isConst() || it->second.expr != render(cases[i])) {
      ADD_FAILURE() << cases[i].type.name << " r = " << cases[i].text << "\n expected "
                    << render(cases[i]) << ", executor " << it->second.expr;
      if (++failures == 10)
        break;
    }
  }
  EXPECT_GE(compared, 1000u);
}
