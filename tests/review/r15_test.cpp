// docs/review/0001 R15: system-header noise, duplicates, macro locations.

#include "review/support.h"

namespace {

size_t countOf(const std::string& text, const std::string& pattern) {
  const std::regex re(pattern);
  return static_cast<size_t>(
      std::distance(std::sregex_iterator(text.begin(), text.end(), re), std::sregex_iterator()));
}

const char* kNulId = "\"id\":\\s*\"KGM-NUL-001\"";

/// analyze the whole directory and return the JSON report.
std::string analyzeJson(const TempDir& t, const std::string& options = "",
                        std::string* console = nullptr) {
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" +
                        t.path("o/r.json") + "\" " + options);
  EXPECT_EQ(r.code, 0) << r.out;
  if (console)
    *console = r.out;
  return slurp(t.path("o/r.json"));
}

} // namespace

TEST(R15, HeaderDefectIsReportedOnceAcrossTus) {
  TempDir t;
  t.write("h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include \"h.h\"\nint a(void){ return bad(); }\n");
  t.write("b.c", "#include \"h.h\"\nint b(void){ return bad(); }\n");
  ASSERT_EQ(
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"")
          .code,
      0);
  const std::string json = slurp(t.path("o/r.json"));
  const std::regex id("\"id\":\\s*\"KGM-NUL-001\"");
  EXPECT_EQ(
      std::distance(std::sregex_iterator(json.begin(), json.end(), id), std::sregex_iterator()), 1);
}

TEST(R15, SystemHeadersAreNotReported) {
  TempDir t;
  t.write("a.c",
          "#include <stdio.h>\n#include <stdlib.h>\nint main(void){ puts(\"x\"); return 0; }\n");
  const auto r =
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_NE(r.out.find(" 0 defects reported"), std::string::npos) << r.out;
}

TEST(R15, MacroFindingPointsAtTheUse) {
  const auto ds =
      analyzeSource("#define DEREF(q) (*(q))\n\nint f(void){ int *p=0; return DEREF(p); }\n");
  ASSERT_FALSE(ds.empty());
  for (const auto& d : ds)
    EXPECT_EQ(d.location.line, 3) << d.checker.name;
}

TEST(R15, MergedHeaderDefectNamesTheIncludingTus) {
  TempDir t;
  t.write("h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include \"h.h\"\nint a(void){ return bad(); }\n");
  t.write("b.c", "#include \"h.h\"\nint b(void){ return bad(); }\n");
  const std::string json = analyzeJson(t);
  EXPECT_EQ(countOf(json, "\"occurrenceTus\":\\s*\\[\"a\\.c\",\\s*\"b\\.c\"\\]"), 1u) << json;
}

TEST(R15, SystemHeadersOptionTurnsThemOn) {
  TempDir t;
  t.write("sys/s.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include <s.h>\nint a(void){ return bad(); }\n");
  const std::string sys = "--clang-arg -isystem --clang-arg \"" + t.path("sys") + "\"";
  EXPECT_EQ(countOf(analyzeJson(t, sys), kNulId), 0u);
  EXPECT_EQ(countOf(analyzeJson(t, sys + " --system-headers"), kNulId), 1u);
}

TEST(R15, HeaderFilterSelectsHeadersByRelativePath) {
  TempDir t;
  t.write("inc/h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include \"inc/h.h\"\nint a(void){ int *q=0; return *q + bad(); }\n");
  EXPECT_EQ(countOf(analyzeJson(t), kNulId), 2u);
  EXPECT_EQ(countOf(analyzeJson(t, "--header-filter \"^inc/\""), kNulId), 2u);
  std::string console;
  const std::string json = analyzeJson(t, "--header-filter \"^other/\"", &console);
  EXPECT_EQ(countOf(json, kNulId), 1u) << json; // a.c is not a header
  EXPECT_EQ(countOf(json, "\"file\":\\s*\"inc/h\\.h\""), 0u) << json;
  EXPECT_EQ(console.find(" 0 filtered"), std::string::npos) << console;
}

TEST(R15, InvalidHeaderFilterIsAUsageError) {
  TempDir t;
  t.write("a.c", "int a(void){ return 0; }\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" +
                        t.path("o/r.json") + "\" --header-filter \"(\"");
  EXPECT_EQ(r.code, 3) << r.out;
  EXPECT_NE(r.out.find("header-filter"), std::string::npos) << r.out;
}

TEST(R15, PrototypesAreNotCountedAndCleanRowsAreNotWritten) {
  TempDir t;
  t.write("h.h", "int x(void);\nint y(int);\n");
  t.write("a.c", "#include \"h.h\"\nint z(void);\nint x(void){ return 0; }\n");
  std::string console;
  const std::string json = analyzeJson(t, "", &console);
  EXPECT_NE(console.find("analyze: 1 functions,"), std::string::npos) << console;
  EXPECT_EQ(json, "[]");
}

TEST(R15, ReportDoesNotDependOnJobs) {
  TempDir t;
  t.write("h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  for (const char* name : {"a", "b", "c", "d", "e"})
    t.write(std::string(name) + ".c",
            "#include \"h.h\"\nint " + std::string(name) + "(void){ return bad(); }\n");
  const std::string one = analyzeJson(t, "--no-store --jobs 1");
  EXPECT_EQ(countOf(one, kNulId), 1u);
  EXPECT_EQ(one, analyzeJson(t, "--no-store --jobs 4"));
}

TEST(R15, FunctionLikeMacroFromAHeaderPointsAtTheUse) {
  TempDir t;
  t.write("m.h", "#define DEREF(q) \\\n  (*(q))\n");
  t.write("a.c", "#include \"m.h\"\n\nint f(void){ int *p=0; return DEREF(p); }\n");
  const std::string json = analyzeJson(t);
  EXPECT_GE(countOf(json, kNulId), 1u) << json;
  EXPECT_EQ(countOf(json, "\"file\":\\s*\"m\\.h\""), 0u) << json;
  EXPECT_EQ(countOf(json, "\"file\":\\s*\"a\\.c\",\\s*\"line\":\\s*3"),
            countOf(json, "\"location\""))
      << json;
}

TEST(R15, LambdaInASystemHeaderIsNotAnalyzed) {
  TempDir t;
  t.write("sys/s.h", "inline int apply(){ auto f = []{ return 1; }; return f(); }\n");
  const std::string file = t.write("a.cpp", "#include <s.h>\nint a(){ return apply(); }\n");
  frontend::ParseOptions po; // bodies are lowered: the driver has to skip them
  po.clangArgs = {"-std=c++20", "-isystem", t.path("sys")};
  auto parsed = frontend::ClangFrontend().parse(file, po);
  ASSERT_TRUE(parsed.ok) << parsed.error;
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  EXPECT_EQ(analysis::runAnalysis(parsed.tu, registry).functionsAnalyzed, 1u);
}
