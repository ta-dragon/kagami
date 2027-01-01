// T-99: deeply nested code ends neither the analyser nor, silently, a function.
#include "review/support.h"

#include "backend/parallel.h"
#include "frontend/clang_frontend.h"

namespace {

std::string repeated(const std::string& part, int times) {
  std::string out;
  out.reserve(part.size() * static_cast<size_t>(times));
  for (int i = 0; i < times; ++i)
    out += part;
  return out;
}

std::string joined(const std::string& item, const std::string& between, int times) {
  return item + repeated(between + item, times - 1);
}

constexpr int kTerms = 100'000;
constexpr const char* kOurs = "nesting deeper than";
/// clang refuses brackets nested deeper than 256 by itself.
constexpr const char* kBrackets = "bracket nesting level";
/// clang itself takes minutes to parse much longer chains of statements.
constexpr int kChain = 10'000;

struct Shape {
  const char* name;
  const char* file;
  std::string code; ///< defines `deep`
  /// Why it is not read completely; null when it is.
  const char* cut;
};
void PrintTo(const Shape& s, std::ostream* os) { *os << s.name; }

std::string elseIfs(int n) {
  std::string out = "int deep(int x){ if (x == 0) return 1;\n";
  for (int i = 0; i < n; ++i)
    out += "else if (x == " + std::to_string(i) + ") return 2;\n";
  return out + "return 0; }\n";
}

const Shape kShapes[] = {
    {"sum", "d.c", "int deep(int x){ return " + joined("x", "+", kTerms) + "; }\n", kOurs},
    {"sum_of_10000", "d.c", "int deep(int x){ return " + joined("x", "+", 10'000) + "; }\n", kOurs},
    {"sum_within_the_limit", "d.c", "int deep(int x){ return " + joined("x", "+", 500) + "; }\n",
     nullptr},
    {"logical", "d.c", "int deep(int x){ return " + joined("x", " && ", kTerms) + "; }\n", kOurs},
    {"assignments", "d.c", "int deep(int x){ " + repeated("x = ", kTerms) + "0; return x; }\n",
     kOurs},
    {"conditionals", "d.c",
     "int deep(int x){ return " + repeated("x == 1 ? 2 : ", kTerms) + "0; }\n", kOurs},
    {"negations", "d.c", "int deep(int x){ return " + repeated("!", kTerms) + "x; }\n", kOurs},
    {"casts", "d.c", "int deep(int x){ return " + repeated("(int)", kTerms) + "x; }\n", kOurs},
    {"else_if_chain", "d.c", elseIfs(kChain), kOurs},
    {"else_if_within_the_limit", "d.c", elseIfs(400), nullptr},
    {"nested_ifs", "d.c",
     "int deep(int x){ " + repeated("if (x) ", kChain) + "return 1; return 0; }\n", kOurs},
    {"global_initializer", "d.c",
     "int big = " + joined("1", "+", kTerms) + ";\nint deep(void){ return big; }\n", kOurs},
    {"long_string_literal", "d.c",
     "const char *deep(void){ return " + repeated("\"a\" ", kTerms) + "; }\n", nullptr},
    {"long_initializer_list", "d.c",
     "int deep(int i){ static const int t[] = {" + joined("1", ",", kTerms) +
         "}; return t[i & 1]; }\n",
     nullptr},
    {"operator_chain", "d.cpp",
     "struct S { S operator+(const char *) const; };\n"
     "S deep(S s){ return s" +
         repeated(" + \"a\"", kTerms) + "; }\n",
     kOurs},
    {"parentheses", "d.c",
     "int deep(int x){ return " + repeated("(", kTerms) + "x" + repeated(")", kTerms) + "; }\n",
     kBrackets},
    {"braced_initializer", "d.c",
     "int deep(void){ int a = " + repeated("{", kTerms) + "1" + repeated("}", kTerms) +
         "; return a; }\n",
     kBrackets},
    {"pointer_type", "d.c", "int deep(int " + repeated("*", 5'000) + "p){ return p == 0; }\n",
     nullptr},
};

class Deep : public ::testing::TestWithParam<Shape> {};

backend::ParallelResult analyzeProject(const TempDir& tmp, unsigned jobs) {
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  backend::ParallelOptions options;
  options.dir = tmp.root.generic_string();
  options.jobs = jobs;
  return backend::parallelAnalyzeDir(options, registry);
}

bool reported(const backend::ParallelResult& result, const std::string& function) {
  for (const auto& r : result.results) {
    if (r.function == function && !r.defects.empty())
      return true;
  }
  return false;
}

TEST_P(Deep, EndsAndSaysSo) {
  const Shape& shape = GetParam();
  TempDir tmp;
  tmp.write(shape.file, shape.code);
  const auto result = analyzeProject(tmp, 1);
  ASSERT_TRUE(result.error.empty()) << result.error;
  ASSERT_EQ(result.units.size(), 1u);
  std::string said;
  for (const auto& tu : result.incompleteTus) {
    for (const auto& d : tu.diagnostics)
      said += d.message + "\n";
  }
  EXPECT_EQ(said.empty(), shape.cut == nullptr) << said.substr(0, 500);
  // Parsed, not lost to a crash that libclang caught.
  EXPECT_EQ(said.find("clang_parseTranslationUnit failed"), std::string::npos);
  if (shape.cut)
    EXPECT_NE(said.find(shape.cut), std::string::npos) << said.substr(0, 500);
}

INSTANTIATE_TEST_SUITE_P(T99, Deep, ::testing::ValuesIn(kShapes),
                         [](const auto& info) { return std::string(info.param.name); });

const char* const kBroken = "int broken(void){ int *p = 0; return *p; }\n";

/// The rest of a file, and of the project, is analysed as ever.
TEST(T99, OtherFunctionsAreStillAnalysed) {
  for (const unsigned jobs : {1u, 4u}) {
    TempDir tmp;
    tmp.write("a.c", "int deep(int x){ return " + joined("x", "+", kTerms) + "; }\n" + kBroken);
    tmp.write("b.c", "int deep(int x);\nint other(void){ int *p = 0; return *p + deep(1); }\n");
    const auto result = analyzeProject(tmp, jobs);
    ASSERT_TRUE(result.error.empty()) << result.error;
    ASSERT_EQ(result.incompleteTus.size(), 1u) << jobs;
    EXPECT_EQ(result.incompleteTus.front().status, core::TuStatus::Partial);
    EXPECT_TRUE(reported(result, "broken")) << jobs;
    EXPECT_TRUE(reported(result, "other")) << jobs;
    EXPECT_FALSE(reported(result, "deep")) << jobs;
  }
}

TEST(T99, DeepCodeInSeveralFiles) {
  for (const unsigned jobs : {1u, 4u}) {
    TempDir tmp;
    tmp.write("a.c", "int first(int x){ return " + joined("x", "+", kTerms) + "; }\n");
    tmp.write("b.c", elseIfs(kChain));
    tmp.write("c.c", "int first(int); int deep(int);\n"
                     "int main(void){ return first(1) + deep(2); }\n");
    const auto result = analyzeProject(tmp, jobs);
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_EQ(result.incompleteTus.size(), 2u) << jobs;
  }
}

/// Callers of the library need not be on a large stack themselves.
TEST(T99, ParseAndAnalyzeOneUnit) {
  TempDir tmp;
  tmp.write("a.c", "int deep(int x){ return " + joined("x", "+", kTerms) + "; }\n" + kBroken);
  frontend::ClangFrontend frontend;
  const auto parsed = frontend.parse(tmp.path("a.c"));
  ASSERT_TRUE(parsed.ok) << parsed.error;
  EXPECT_EQ(parsed.status, core::TuStatus::Partial);
  ASSERT_FALSE(parsed.errors.empty());
  EXPECT_NE(parsed.errors.front().message.find("nesting deeper than"), std::string::npos);
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  const auto result = analysis::runAnalysis(parsed.tu, registry);
  EXPECT_FALSE(result.results.empty());
}

} // namespace
