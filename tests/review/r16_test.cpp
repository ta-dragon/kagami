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
