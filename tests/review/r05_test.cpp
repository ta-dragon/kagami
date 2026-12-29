// docs/review/0001 R05 — a TU that failed to parse must not be reported as success.
#include "review/support.h"

#ifdef _WIN32
#include <windows.h>
#endif

TEST(R05, BrokenTuIsReportedAndExitCodeIs2) {
  TempDir t;
  t.write("ok.c", "int g(void){ int *p=0; return *p; }\n");
  t.write("bad.c", "#include \"no_such_header.h\"\nint f(void){ return 0; }\n");
  const auto r =
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_NE(r.out.find("no_such_header.h"), std::string::npos) << r.out;
  EXPECT_NE(slurp(t.path("o/r.json")).find("KGM-NUL-001"), std::string::npos)
      << "正常な TU の結果は残ること";
}

TEST(R05, GateMustNotPassWhenTheTuFailed) {
  TempDir t;
  t.write("a.c", "int a = ;\nint b = ;\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" +
                        t.path("o/r.json") + "\" --clang-arg -ferror-limit=1 --gate-max-defects 0");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_EQ(r.out.find("gate passed"), std::string::npos) << r.out;
}

namespace {
/// FR-CAP-004: a project with three kinds of broken TU next to a good one.
/// The unreadable one is held open without any sharing for the object's life.
struct BrokenProject {
  TempDir t;
#ifdef _WIN32
  HANDLE lock = INVALID_HANDLE_VALUE;
#endif
  BrokenProject() {
    t.write("good.c", "int g(void){ return 0; }\n");
    t.write("missing.c", "#include \"no_such_header.h\"\nint f(void){ return 0; }\n");
    t.write("syntax.c", "int h(void){ return 0 }\n");
    t.write("locked.c", "int k(void){ return 0; }\n");
#ifdef _WIN32
    lock = CreateFileW((t.root / "locked.c").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
#else
    fs::permissions(t.root / "locked.c", fs::perms::none);
#endif
  }
  ~BrokenProject() {
#ifdef _WIN32
    if (lock != INVALID_HANDLE_VALUE)
      CloseHandle(lock);
#endif
  }
  CliRun analyze(const std::string& format, const std::string& extra = "") const {
    return runCli("analyze \"" + t.root.generic_string() + "\" --format " + format + " --out \"" +
                  t.path("o/r." + format) + "\" " + extra);
  }
};

void expectContains(const std::string& text, const std::string& needle) {
  EXPECT_NE(text.find(needle), std::string::npos) << needle << " not in:\n" << text;
}
} // namespace

TEST(R05, ThreeKindsOfBrokenTuAppearInEveryOutput) {
  BrokenProject p;
  // T-81 (R15): clean functions have no JSON row, so give the good TU a finding
  // to prove it is still analyzed.
  p.t.write("good.c", "int g(void){ int *p=0; return *p; }\n");
  for (const std::string format : {"json", "sarif", "html"}) {
    const auto r = p.analyze(format);
    EXPECT_EQ(r.code, 2) << r.out;
    const std::string report = slurp(p.t.path("o/r." + format));
    for (const std::string& text : {r.out, report}) {
      expectContains(text, "missing.c");
      expectContains(text, "no_such_header.h");
      expectContains(text, "syntax.c");
      expectContains(text, "after return statement");
      expectContains(text, "locked.c");
      expectContains(text, "cannot read");
    }
  }
  const std::string json = slurp(p.t.path("o/r.json"));
  expectContains(json, "\"status\": \"failed\"");
  expectContains(json, "\"status\": \"partial\"");
  expectContains(json, "\"function\": \"g\"");
  expectContains(slurp(p.t.path("o/r.sarif")), "\"executionSuccessful\":false");
}

TEST(R05, AllowPartialRestoresExitCode0Or1) {
  BrokenProject p;
  const auto ok = p.analyze("json", "--allow-partial");
  EXPECT_EQ(ok.code, 0) << ok.out;
  expectContains(ok.out, "missing.c");
  expectContains(ok.out, "syntax.c");

  p.t.write("bug.c", "int b(void){ int *p=0; return *p; }\n");
  const auto gate = p.analyze("json", "--allow-partial --gate-max-defects 0");
  EXPECT_EQ(gate.code, 1) << gate.out;
  expectContains(gate.out, "gate failed");

  const auto pass = p.analyze("json", "--allow-partial --gate-max-defects 100");
  EXPECT_EQ(pass.code, 0) << pass.out;
  expectContains(pass.out, "gate inconclusive");
  EXPECT_EQ(pass.out.find("gate passed"), std::string::npos) << pass.out;
}

TEST(R05, IncompleteTuBeatsGateViolationAndUsageBeatsBoth) {
  TempDir t;
  t.write("bug.c", "int b(void){ int *p=0; return *p; }\n");
  t.write("syntax.c", "int h(void){ return 0 }\n");
  const std::string base =
      "analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"";
  const auto gate = runCli(base + " --gate-max-defects 0");
  EXPECT_EQ(gate.code, 2) << gate.out;
  expectContains(gate.out, "gate inconclusive");
  EXPECT_EQ(gate.out.find("gate passed"), std::string::npos) << gate.out;
  const auto usage = runCli(base + " --min-integrity 9");
  EXPECT_EQ(usage.code, 3) << usage.out;
}
