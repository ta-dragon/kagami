// docs/review/0001 R16 detection tests (T-76).
#include "core/path.h"
#include "review/support.h"

namespace {
std::vector<std::string> fps(const std::string& src, const std::string& checker) {
  std::vector<std::string> v;
  for (const auto& d : analyzeSource(src))
    if (d.checker.name == checker)
      v.push_back(backend::fingerprintOf(d));
  return v;
}
} // namespace

TEST(R16, TwoDefectsInOneFunctionDiffer) {
  const auto v =
      fps("int f(void){\n int d=0;\n int x=1/d;\n int y=2/d;\n return x+y;\n}\n", "DIV_BY_ZERO");
  ASSERT_EQ(v.size(), 2u);
  EXPECT_NE(v[0], v[1]);
}

TEST(R16, UnrelatedStatementKeepsIdentity) {
  const auto a = fps("int f(void){\n int d=0;\n int x=1/d;\n return x;\n}\n", "DIV_BY_ZERO");
  const auto b = fps("int f(void){\n int d=0;\n int z=42;\n int x=1/d;\n (void)z;\n return x;\n}\n",
                     "DIV_BY_ZERO");
  ASSERT_EQ(a.size(), 1u);
  ASSERT_EQ(b.size(), 1u);
  EXPECT_EQ(a[0], b[0]);
}

TEST(R16, SameNamedStaticsInDifferentFilesDiffer) {
  analysis::Defect a, b;
  a.checker.id = b.checker.id = "KGM-NUL-001";
  a.function = b.function = "init";
  a.location.file = "src/a.c";
  b.location.file = "src/b.c";
  EXPECT_NE(backend::fingerprintOf(a), backend::fingerprintOf(b));
}

TEST(R16, JsonReportCarriesTheFingerprint) {
  TempDir t;
  t.write("a.c", "int f(void){ int *p=0; return *p; }\n");
  ASSERT_EQ(
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"")
          .code,
      0);
  EXPECT_FALSE(
      std::regex_search(slurp(t.path("o/r.json")), std::regex("\"fingerprint\":\\s*\"\"")));
}

// ---- remaining done criteria ----------------------------------------------

namespace {
std::vector<std::string> divFps(const std::string& src, const std::string& ext = "c") {
  std::vector<std::string> v;
  for (const auto& d : analyzeSource(src, ext))
    if (d.checker.name == "DIV_BY_ZERO")
      v.push_back(backend::fingerprintOf(d));
  std::sort(v.begin(), v.end());
  return v;
}
size_t distinct(const std::vector<std::string>& v) {
  return std::set<std::string>(v.begin(), v.end()).size();
}
const std::string kF = "int f(void){\n int d=0;\n int x=1/d;\n return x;\n}\n";
const std::string kG = "int g(void){\n int e=0;\n int y=2/e;\n return y;\n}\n";
} // namespace

TEST(R16, BlankLinesAndReorderedFunctionsKeepIdentity) {
  const auto a = divFps(kF + kG);
  ASSERT_EQ(a.size(), 2u);
  EXPECT_EQ(a, divFps("\n\n\n" + kF + "\n\n" + kG));
  EXPECT_EQ(a, divFps(kG + kF));
  EXPECT_EQ(
      a,
      divFps("int f(void){\n\n     int d = 0;\n\n     int x  =  1 / d;\n     return x;\n}\n" + kG));
}

TEST(R16, OverloadsDiffer) {
  const auto v = divFps("int f(int){ int d=0; int x=1/d; return x; }\n"
                        "int f(long){ int d=0; int x=1/d; return x; }\n",
                        "cpp");
  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(distinct(v), 2u);
}

TEST(R16, NamespacesAndAnonymousNamespaceDiffer) {
  const auto v = divFps("namespace { int f(){ int d=0; int x=1/d; return x; } }\n"
                        "namespace a { int f(){ int d=0; int x=1/d; return x; } }\n"
                        "namespace b { int f(){ int d=0; int x=1/d; return x; } }\n",
                        "cpp");
  ASSERT_EQ(v.size(), 3u);
  EXPECT_EQ(distinct(v), 3u);
}

TEST(R16, TemplateSpecializationsDiffer) {
  const auto v = divFps("template<class T> int f(T){ int d=0; int x=1/d; return x; }\n"
                        "template<> int f<int>(int){ int d=0; int x=1/d; return x; }\n"
                        "template<> int f<long>(long){ int d=0; int x=1/d; return x; }\n",
                        "cpp");
  ASSERT_GE(v.size(), 2u);
  EXPECT_EQ(distinct(v), v.size());
}

TEST(R16, UnrelatedAllocationKeepsIdentityDespiteInternalNumbering) {
  const auto leak = [](const std::string& before) {
    std::vector<std::string> v;
    for (const auto& d : analyzeSource("#include <stdlib.h>\nvoid f(void){\n" + before +
                                       " char *p = malloc(8);\n (void)p;\n}\n"))
      if (d.checker.name == "RESOURCE_LEAK" || d.checker.name == "LEAK")
        v.push_back(backend::fingerprintOf(d));
    return v;
  };
  const auto a = leak("");
  const auto b = leak(" char *q = malloc(4);\n free(q);\n");
  ASSERT_EQ(a.size(), 1u);
  EXPECT_EQ(a, b);
}

TEST(R16, IdenticalDefectsGetAnOccurrenceIndexIndependentOfOrder) {
  analysis::Defect d;
  d.checker.id = "KGM-NUL-001";
  d.location = {"a.c", 3, 1};
  analysis::Defect twin = d;
  twin.location.line = 9;
  std::vector<analysis::AnalysisResult> forward = {{"f", "a.c", {d, twin}}};
  std::vector<analysis::AnalysisResult> backward = {{"f", "a.c", {twin, d}}};
  backend::assignFingerprints(forward);
  backend::assignFingerprints(backward);
  const auto& f = forward[0].defects;
  EXPECT_NE(f[0].fingerprint, f[1].fingerprint);
  EXPECT_EQ(f[0].fingerprint, backend::fingerprintOf(d)); // a later twin changes nothing
  EXPECT_EQ(f[0].fingerprint, backward[0].defects[1].fingerprint);
  EXPECT_EQ(f[1].fingerprint, backward[0].defects[0].fingerprint);
}

TEST(R16, JsonSarifAndDbAgreeForAnyJobCountAndCheckout) {
  const auto run = [](const TempDir& t, const std::string& format, const std::string& jobs) {
    const std::string out = t.path("o/r." + format + jobs);
    runCli("analyze \"" + t.path("src") + "\" --out \"" + out + "\" --format " + format +
           " --jobs " + jobs);
    return slurp(out);
  };
  const auto collect = [](const std::string& text, const char* pattern) {
    const std::regex re(pattern);
    std::multiset<std::string> out;
    for (std::sregex_iterator it(text.begin(), text.end(), re), end; it != end; ++it)
      out.insert((*it)[1].str());
    return out;
  };
  const std::string code = "static int init(void){ int *p=0; return *p; }\n"
                           "int main(void){ return init(); }\n";
  TempDir t, other;
  for (const TempDir* dir : {&t, &other}) {
    dir->write("src/a.c", code);
    dir->write("src/sub/a.c", code);
  }
  const auto json = collect(run(t, "json", "1"), "\"fingerprint\":\\s*\"([0-9a-f]{40})\"");
  ASSERT_GE(json.size(), 2u);
  EXPECT_EQ(std::set<std::string>(json.begin(), json.end()).size(), json.size());
  EXPECT_EQ(json, collect(run(t, "json", "4"), "\"fingerprint\":\\s*\"([0-9a-f]{40})\""));
  EXPECT_EQ(json, collect(run(other, "json", "2"), "\"fingerprint\":\\s*\"([0-9a-f]{40})\""));
  EXPECT_EQ(json, collect(run(t, "sarif", "1"), "\"kagami/v2\":\\s*\"([0-9a-f]{40})\""));
}

TEST(R16, NonAsciiProjectPathKeepsIdentity) {
  // T-76/T-75 integration: identity is project-relative in any directory.
  std::vector<std::string> seen;
  for (const char8_t* dir : {u8"plain", u8"日本語"}) {
    TempDir t;
    const fs::path root = t.root / fs::path(dir);
    fs::create_directories(root);
    std::ofstream(root / fs::path(u8"ソース.c")) << "int f(void){ int *p=0; return *p; }\n";
    const std::u8string u = root.generic_u8string();
    ASSERT_EQ(runCli("analyze \"" + core::toFsPath(std::string(u.begin(), u.end())).string() +
                     "\" --out \"" + t.path("o/r.json") + "\"")
                  .code,
              0);
    const std::string json = slurp(t.path("o/r.json"));
    std::smatch m;
    ASSERT_TRUE(std::regex_search(json, m, std::regex("\"fingerprint\":\\s*\"([0-9a-f]{40})\"")));
    seen.push_back(m[1]);
  }
  EXPECT_EQ(seen[0], seen[1]);
}

// ---- T-76a: which function a defect belongs to ------------------------------

namespace {
/// A function body with one division by zero.
const std::string kBody = "{ int d=0; int x=1/d; return x; }\n";

void expectDistinct(const std::string& src, size_t n) {
  const auto v = divFps(src, "cpp");
  ASSERT_EQ(v.size(), n) << src;
  // Occurrence indexes are assigned later; fingerprintOf ignores them, so
  // equal values here mean the functions are not told apart.
  EXPECT_EQ(distinct(v), n) << src;
}
} // namespace

TEST(R16, OutOfLineMembersCarryTheirClass) {
  expectDistinct("struct A{ int f(); }; struct B{ int f(); };\n"
                 "int A::f()" +
                     kBody + "int B::f()" + kBody,
                 2);
  expectDistinct("namespace n { struct O{ struct I{ int f(); }; }; }\n"
                 "struct O{ struct I{ int f(); }; };\n"
                 "int n::O::I::f()" +
                     kBody + "int O::I::f()" + kBody,
                 2);
}

TEST(R16, InlineAndOutOfLineDefinitionsAgree) {
  const std::string inl = "namespace n { struct A{ int f(int v)" + kBody + "}; }\n";
  const std::string out = "namespace n { struct A{ int f(int); }; }\n"
                          "int n::A::f(const int v)" +
                          kBody;
  EXPECT_EQ(divFps(inl, "cpp"), divFps(out, "cpp"));
  const std::string tinl = "template<class T> struct X{ int f(T)" + kBody + "};\n";
  const std::string tout = "template<class T> struct X{ int f(T); };\n"
                           "template<class U> int X<U>::f(U)" +
                           kBody;
  EXPECT_EQ(divFps(tinl, "cpp"), divFps(tout, "cpp"));
}

TEST(R16, TemplateArgumentsAndOverloadsDiffer) {
  expectDistinct("template<class T> int f()" + kBody + "template<> int f<int>()" + kBody +
                     "template<> int f<long>()" + kBody,
                 3);
  expectDistinct("template<int N> int f()" + kBody + "template<> int f<1>()" + kBody +
                     "template<> int f<2>()" + kBody,
                 3);
  expectDistinct("template<class T> int f(T)" + kBody + "template<class T> int f(T*)" + kBody, 2);
  expectDistinct("template<class T> int f()" + kBody + "template<int N> int f()" + kBody, 2);
  expectDistinct("struct S{ int f() const" + kBody + "int f()" + kBody + "};\n", 2);
}

TEST(R16, ClassTemplateSpecializationMembersDiffer) {
  expectDistinct("template<class T> struct X{ int f()" + kBody + "};\n" +
                     "template<> struct X<int>{ int f()" + kBody + "};\n" +
                     "template<> struct X<long>{ int f()" + kBody + "};\n" +
                     "template<class T> struct X<T*>{ int f()" + kBody + "};\n",
                 4);
  expectDistinct("template<class T> struct Y{ int f(); };\n"
                 "template<> int Y<int>::f()" +
                     kBody + "template<> int Y<long>::f()" + kBody,
                 2);
}

TEST(R16, LocalClassMembersDiffer) {
  const auto v = divFps("void g(){ struct L{ int f()" + kBody + "}; }\n" +
                            "void h(){ struct L{ int f()" + kBody + "}; }\n",
                        "cpp");
  // Each defect is also reported under the enclosing function.
  ASSERT_GE(v.size(), 2u);
  EXPECT_EQ(distinct(v), v.size());
}

TEST(R16, IdentityDoesNotDependOnPositions) {
  const std::string code = "namespace { struct A{ int f(); }; }\n"
                           "int A::f()" +
                           kBody + "struct { int g()" + kBody +
                           "} anon;\n"
                           "int h(){ auto l = []" +
                           kBody +
                           "; return l(); }\n"
                           "template<class F> int call(F)" +
                           kBody +
                           "auto lam = []{ return 0; };\n"
                           "template<> int call<decltype(lam)>(decltype(lam))" +
                           kBody + "int (*p)() = []() -> int " + kBody.substr(0, kBody.size() - 1) +
                           ";\n";
  const auto a = divFps(code, "cpp");
  ASSERT_GE(a.size(), 5u);
  EXPECT_EQ(a, divFps("\n\n// moved\nint unrelated;\n\n" + code, "cpp"));
}

TEST(R16, LineMacroDoesNotEnterTheFingerprint) {
  const std::string code = "int g(int, int);\n"
                           "#define LOG(v) g((v), __LINE__)\n"
                           "int f(void){ int d=0; return LOG(1/d) + g(__LINE__, 1/d); }\n";
  EXPECT_EQ(divFps(code), divFps("\n\n\n" + code));
}
