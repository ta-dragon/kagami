// docs/review/0001 R26 — Windows path handling.
#include "review/support.h"

#include "cli/git_diff.h"
#include "core/path.h"
#include "report/sarif.h"

TEST(R26, SarifUriIsAValidUriReference) {
  report::Report rep;
  analysis::AnalysisResult row;
  analysis::Defect d;
  d.checker.id = "KGM-NUL-001";
  d.location.file = "src\\my dir\\a.c";
  d.location.line = 1;
  row.defects.push_back(d);
  rep.results.push_back(row);
  const std::string j = report::sarifToJson(rep).json;
  EXPECT_NE(j.find("src/my%20dir/a.c"), std::string::npos) << j;
  EXPECT_NE(j.find("\"uriBaseId\":\"%SRCROOT%\""), std::string::npos) << j;
}

TEST(R26, NonAsciiPathIsAnalyzed) {
  TempDir t;
  const fs::path p = t.root / fs::path(u8"\u65e5\u672c\u8a9e.c");
  std::ofstream(p) << "int f(void){ int *q=0; return *q; }\n";
  const auto r =
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") + "\"");
  EXPECT_EQ(r.code, 0) << r.out;
}

TEST(R26, DiffHunkMatchesRegardlessOfSeparator) {
  TempDir t;
  std::string file = t.write("a.c", "int f(void){ int *p=0; return *p; }\n");
  std::replace(file.begin(), file.end(), '/', '\\');
  const auto r =
      runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") +
             "\" --gate-max-defects 0 --diff-aware main --diff-hunk \"" + file + "|1|1\"");
  EXPECT_EQ(r.code, 1) << r.out;
}

namespace {

const char* const kBug = "int f(void){ int *p=0; return *p; }\n";

/// Two same-named, identical files in different directories.
struct TwoFiles {
  TempDir t;
  std::string top, sub;
  TwoFiles() {
    top = t.write("a.c", kBug);
    sub = t.write("sub/a.c", kBug);
  }
  CliRun analyze(const std::string& extra) const {
    return runCli("analyze \"" + t.root.generic_string() + "\" --out \"" + t.path("o/r.json") +
                  "\" " + extra);
  }
  void expectOnly(const std::string& spelling, const std::string& expected) const {
    for (const std::string& option :
         {"--diff-hunk \"" + spelling + "|1|1\"", "--diff-function \"" + spelling + "|f\""}) {
      const auto r = analyze(option);
      EXPECT_EQ(r.code, 0) << option << "\n" << r.out;
      EXPECT_NE(r.out.find("diff-aware: reported=1 filtered=1"), std::string::npos)
          << option << "\n"
          << r.out;
      const std::string json = slurp(t.path("o/r.json"));
      const size_t defect = json.find("KGM-NUL-001");
      ASSERT_NE(defect, std::string::npos) << json;
      // Every event of the surviving defect points into the selected file.
      EXPECT_NE(json.find("\"loc\": \"" + expected, defect), std::string::npos) << option << "\n"
                                                                                << json;
    }
  }
};

std::string backslashes(std::string s) {
  std::replace(s.begin(), s.end(), '/', '\\');
  return s;
}

std::string flipDrive(std::string s) {
  s[0] = static_cast<char>(std::islower(static_cast<unsigned char>(s[0])) ? std::toupper(s[0])
                                                                          : std::tolower(s[0]));
  return s;
}

} // namespace

TEST(R26, AbsoluteRelativeSeparatorAndDriveCaseSelectTheSameFile) {
  TwoFiles f;
  f.expectOnly(f.top, "a.c:");
  f.expectOnly(backslashes(f.top), "a.c:");
  f.expectOnly(flipDrive(f.top), "a.c:");
  f.expectOnly("a.c", "a.c:");
  f.expectOnly("./a.c", "a.c:");
  f.expectOnly("sub/a.c", "sub/a.c:");
  f.expectOnly("sub\\a.c", "sub/a.c:");
  f.expectOnly(flipDrive(backslashes(f.sub)), "sub/a.c:");
}

TEST(R26, ReportPathsAreProjectRelative) {
  TwoFiles f;
  const auto r = f.analyze("");
  EXPECT_EQ(r.code, 0) << r.out;
  const std::string json = slurp(f.t.path("o/r.json"));
  EXPECT_NE(json.find("\"file\": \"sub/a.c\""), std::string::npos) << json;
  EXPECT_EQ(json.find(f.t.root.filename().string()), std::string::npos) << json;
}

TEST(R26, UnmatchedHunkFileIsUsageError) {
  TwoFiles f;
  for (const std::string option : {"--diff-hunk \"nope.c|1|1\"", "--diff-hunk \"other/a.c|1|1\"",
                                   "--diff-function \"nope.c|f\""}) {
    const auto r = f.analyze(option + " --gate-max-defects 0");
    EXPECT_EQ(r.code, 3) << r.out;
    EXPECT_EQ(r.out.find("gate passed"), std::string::npos) << r.out;
  }
}

TEST(R26, HeaderHunkIsAccepted) {
  TempDir t;
  t.write("h.h", "static int f(void){ int *p=0; return *p; }\n");
  t.write("a.c", "#include \"h.h\"\nint g(void){ return f(); }\n");
  const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --out \"" +
                        t.path("o/r.json") + "\" --gate-max-defects 0 --diff-hunk \"h.h|1|1\"");
  EXPECT_EQ(r.code, 1) << r.out;
}

namespace {
int git(const TempDir& t, const std::string& args) {
  const std::string cmd = "git -C \"" + t.root.generic_string() +
                          "\" -c user.name=t -c user.email=t@example.invalid "
                          "-c core.autocrlf=false -c commit.gpgsign=false " +
                          args + " >" + testing_support::kNullDevice + " 2>&1";
  return std::system(cmd.c_str());
}
} // namespace

TEST(R26, DiffAwareRefObtainsHunksFromGit) {
  TempDir t;
  t.write("old.c", "int f(void){ int *p=0; return *p; }\n");
  t.write("my dir/n.c", "int g(void){ return 0; }\n");
  ASSERT_EQ(git(t, "init -q"), 0);
  ASSERT_EQ(git(t, "add ."), 0);
  ASSERT_EQ(git(t, "commit -q -m base"), 0);
  const std::string base = "analyze \"" + t.root.generic_string() + "\" --out \"" +
                           t.path("o/r.json") + "\" --gate-max-defects 0 --diff-aware HEAD";
  const auto clean = runCli(base);
  EXPECT_EQ(clean.code, 0) << clean.out;
  EXPECT_NE(clean.out.find("diff-aware: reported=0 filtered=1"), std::string::npos) << clean.out;

  t.write("my dir/n.c", "int g(void){ int *p=0; return *p; }\n");
  const auto changed = runCli(base);
  EXPECT_EQ(changed.code, 1) << changed.out;
  EXPECT_NE(changed.out.find("diff-aware: reported=1 filtered=1"), std::string::npos)
      << changed.out;

  ASSERT_EQ(git(t, "checkout -q -- ."), 0);
  const fs::path japanese = t.root / fs::path(u8"\u65e5\u672c.c"); // untracked, then tracked
  std::ofstream(japanese) << "int j(void){ return 0; }\n";
  ASSERT_EQ(git(t, "add ."), 0);
  ASSERT_EQ(git(t, "commit -q -m japanese"), 0);
  std::ofstream(japanese) << "int j(void){ int *p=0; return *p; }\n";
  const auto unicode = runCli(base);
  EXPECT_EQ(unicode.code, 1) << unicode.out;
  ASSERT_EQ(git(t, "checkout -q -- ."), 0);
  t.write("new.c", "int h(void){ int *p=0; return *p; }\n"); // untracked
  const auto untracked = runCli(base);
  EXPECT_EQ(untracked.code, 1) << untracked.out;
}

TEST(R26, SharedPathFunctions) {
  EXPECT_EQ(core::normalizePath("c:\\a\\.\\b\\..\\c.c"), "C:/a/c.c");
  EXPECT_FALSE(core::samePath("x/a.c", "y/a.c"));
  EXPECT_TRUE(core::samePath(".\\x\\a.c", "x/a.c"));
#ifdef _WIN32
  EXPECT_TRUE(core::samePath("C:/Dir/A.c", "c:\\dir\\a.C"));
  EXPECT_EQ(core::projectRelative("c:\\P\\Sub\\a.c", "C:/p"), "Sub/a.c");
  EXPECT_EQ(core::projectRelative("C:/pp/a.c", "C:/p"), "C:/pp/a.c");
#endif
  EXPECT_EQ(core::pathToUri("C:\\my dir\\a#1.c"), "file:///C:/my%20dir/a%231.c");
  EXPECT_EQ(core::pathToUri("a:b/100%.c"), "a%3Ab/100%25.c");
}

TEST(R26, UnifiedDiffParsing) {
  const std::string diff = "diff --git a/x y.c b/x y.c\n--- a/x y.c\t\n+++ b/x y.c\t\n"
                           "@@ -1 +1,2 @@\n-a\n+++ b/not-a-header.c\n@@ -9,2 +8,0 @@\n-b\n"
                           "diff --git a/gone.c b/gone.c\n--- a/gone.c\n+++ /dev/null\n"
                           "@@ -1 +0,0 @@\n-z\n";
  const auto hunks = cli::parseUnifiedDiff(diff, "R");
  ASSERT_EQ(hunks.size(), 2u);
  EXPECT_EQ(hunks[0].file, "R/x y.c");
  EXPECT_EQ(hunks[0].startLine, 1);
  EXPECT_EQ(hunks[0].endLine, 2);
  EXPECT_EQ(hunks[1].startLine, 8);
  EXPECT_EQ(hunks[1].endLine, 9);
}

TEST(R26, DiffAwareRefIsNeverTreatedAsOptionOrShell) {
  TempDir t;
  t.write("a.c", kBug);
  ASSERT_EQ(git(t, "init -q"), 0);
  const std::string base = "analyze \"" + t.root.generic_string() + "\" --out \"" +
                           t.path("o/r.json") + "\" --diff-aware ";
  const auto option = runCli(base + "\"--output=" + t.path("pwned") + "\"");
  EXPECT_EQ(option.code, 3) << option.out;
  EXPECT_FALSE(fs::exists(t.path("pwned")));
  const auto shell = runCli(base + "\"x & echo INJECTED\"");
  EXPECT_EQ(shell.code, 3) << shell.out;
  EXPECT_EQ(shell.out.find("\nINJECTED"), std::string::npos) << shell.out;
}

TEST(R26, NonAsciiDirectoryArgumentAndOutputAreUtf8) {
  TempDir t;
  const fs::path dir = t.root / fs::path(u8"\u65e5\u672c \u8a9e");
  fs::create_directories(dir);
  std::ofstream(dir / fs::path(u8"\u6e2c\u8a66.c")) << kBug;
  const fs::path out = dir / fs::path(u8"\u51fa\u529b.sarif");
#ifdef _WIN32
  // The wide API, so that the arguments do not pass through the ANSI codepage.
  const std::wstring cmd = L"\"\"" + fs::path(KAGAMI_EXE).wstring() + L"\" analyze \"" +
                           dir.wstring() + L"\" --format sarif --out \"" + out.wstring() +
                           L"\" 2>&1\"";
  FILE* pipe = _wpopen(cmd.c_str(), L"rb");
  ASSERT_NE(pipe, nullptr);
  std::string text;
  char buf[4096];
  while (size_t n = fread(buf, 1, sizeof buf, pipe))
    text.append(buf, n);
  EXPECT_EQ(_pclose(pipe), 0) << text;
#else
  const CliRun run =
      runCli("analyze \"" + dir.string() + "\" --format sarif --out \"" + out.string() + "\"");
  EXPECT_EQ(run.code, 0) << run.out;
  const std::string& text = run.out;
#endif
  const std::u8string utf8 = u8"\u51fa\u529b.sarif";
  EXPECT_NE(text.find(std::string(utf8.begin(), utf8.end())), std::string::npos) << text;
  ASSERT_TRUE(fs::exists(out)) << text;
  std::ifstream in(out, std::ios::binary);
  const std::string sarif{std::istreambuf_iterator<char>(in), {}};
  EXPECT_NE(sarif.find("\"uri\":\"%E6%B8%AC%E8%A9%A6.c\""), std::string::npos) << sarif;
}
