// tests/cli_analyze_test.cpp — kagami analyze CLI (T-59/T-62/T-63).

#include "cli/analyze.h"
#include "report/json.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::cli;

namespace {

class CliStubChecker final : public Checker {
 public:
  CliStubChecker(CheckerMeta meta, int integrity, Impact impact)
      : meta_(std::move(meta)), integrity_(integrity), impact_(impact) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) override {
    budget.consume(1);
    if (fn.name != "bad")
      return {};
    Defect defect;
    defect.checker = {meta_.id, meta_.name};
    defect.integrity = integrity_;
    defect.impact = impact_;
    defect.state = DefectState::New;
    defect.location = {fn.loc.file, static_cast<int>(fn.loc.line), static_cast<int>(fn.loc.col)};
    defect.function = fn.name;
    defect.notes = {"cli stub"};
    return {std::move(defect)};
  }

 private:
  CheckerMeta meta_;
  int integrity_;
  Impact impact_ = Impact::High;
};

std::unique_ptr<CliStubChecker> makeCliStub(int integrity, Impact impact = Impact::High) {
  CheckerMeta meta;
  meta.id = "KGM-CLI-001";
  meta.name = "CLI_STUB";
  meta.kind = CheckerKind::Defect;
  meta.category = "test";
  meta.engine = EngineKind::Symbolic;
  meta.integrity = integrity;
  meta.impact = Impact::High;
  meta.defaultEnabled = true;
  return std::make_unique<CliStubChecker>(std::move(meta), integrity, impact);
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

std::filesystem::path makeFixture(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  writeFile(root / "bad.c", "int bad(void) { int *p = 0; return *p; }\n");
  writeFile(root / "good.c", "int good(void) { return 0; }\n");
  return root;
}

AnalyzeOptions makeOptions(const std::filesystem::path& root, const std::string& format,
                           int minIntegrity = 1) {
  AnalyzeOptions options;
  options.dir = root.generic_string();
  options.out = (root / "reports" / ("report." + format)).generic_string();
  options.format = format;
  options.minIntegrity = minIntegrity;
  options.jobs = 1; // deterministic v0 CLI path; T-55 jobs=0/N remain available
  return options;
}

analysis::Defect makeDiffDefect(const std::string& id, const std::string& function,
                                const std::string& file, int line, bool withEvent,
                                int integrity = 1, Impact impact = Impact::Low) {
  analysis::Defect defect;
  defect.id = id;
  defect.checker.id = "KGM-CLI-DIFF-001";
  defect.checker.name = "CLI_DIFF_STUB";
  defect.integrity = integrity;
  defect.impact = impact;
  defect.state = DefectState::New;
  defect.function = function;
  defect.location = {file, line, 1};
  if (withEvent) {
    analysis::DefectEvent event;
    event.loc.file = file;
    event.loc.line = line;
    event.loc.column = 1;
    defect.events = {std::move(event)};
  }
  return defect;
}

analysis::AnalysisResult makeDiffResult(const std::string& file, const std::string& function,
                                        std::vector<analysis::Defect> defects) {
  analysis::AnalysisResult result;
  result.file = file;
  result.function = function;
  result.defects = std::move(defects);
  return result;
}

kagami::cli::DiffHunk makeLineHunk(const std::string& file, int startLine, int endLine) {
  kagami::cli::DiffHunk hunk;
  hunk.file = file;
  hunk.startLine = startLine;
  hunk.endLine = endLine;
  return hunk;
}

kagami::cli::DiffHunk makeFunctionHunk(const std::string& file, const std::string& function) {
  kagami::cli::DiffHunk hunk;
  hunk.file = file;
  hunk.function = function;
  return hunk;
}

class CliDiffStubChecker final : public Checker {
 public:
  explicit CliDiffStubChecker(CheckerMeta meta) : meta_(std::move(meta)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) override {
    budget.consume(1);
    if (fn.name != "bad")
      return {};
    std::vector<Defect> defects;
    defects.push_back(makeDiffDefect("df-diff-in", "bad", "src/a.c", 15, true, 1, Impact::Low));
    defects.push_back(makeDiffDefect("df-diff-out", "bad", "src/a.c", 99, true, 4, Impact::High));
    return defects;
  }

 private:
  CheckerMeta meta_;
};

std::unique_ptr<Checker> makeDiffStub() {
  CheckerMeta meta;
  meta.id = "KGM-CLI-DIFF-001";
  meta.name = "CLI_DIFF_STUB";
  meta.kind = CheckerKind::Defect;
  meta.category = "test";
  meta.engine = EngineKind::Symbolic;
  meta.integrity = 1;
  meta.impact = Impact::Low;
  meta.defaultEnabled = true;
  return std::make_unique<CliDiffStubChecker>(std::move(meta));
}

} // namespace

TEST(CliAnalyze, JsonSuccess) {
  CheckerRegistry defaults;
  ASSERT_TRUE(registerDefaultCheckers(defaults));
  EXPECT_EQ(defaults.size(), 23u); // all implemented defect checkers are wired
  auto root = makeFixture("kagami_cli_json");
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeCliStub(4)));
  auto options = makeOptions(root, "json");
  auto result = analyzeDir(options, registry);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  EXPECT_EQ(result.defectsFiltered, 0u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  EXPECT_NE(json.find("KGM-CLI-001"), std::string::npos);
  EXPECT_NE(json.find("bad"), std::string::npos);
  EXPECT_NE(json.find("good"), std::string::npos);
  EXPECT_NE(json.find("defects"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, HtmlSuccess) {
  auto root = makeFixture("kagami_cli_html");
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeCliStub(4)));
  auto options = makeOptions(root, "html");
  auto result = analyzeDir(options, registry);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string html = readFile(options.out);
  EXPECT_NE(html.find("<!doctype html>"), std::string::npos);
  EXPECT_NE(html.find("Results:"), std::string::npos);
  EXPECT_NE(html.find("Defects:"), std::string::npos);
  EXPECT_NE(html.find("KGM-CLI-001"), std::string::npos);
  EXPECT_NE(html.find("bad"), std::string::npos);
  EXPECT_NE(html.find("good"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, SarifSuccess) {
  auto root = makeFixture("kagami_cli_sarif");
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeCliStub(4)));
  auto options = makeOptions(root, "sarif");
  auto result = analyzeDir(options, registry);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string sarif = readFile(options.out);
  EXPECT_NE(sarif.find("2.1.0"), std::string::npos);
  EXPECT_NE(sarif.find("KGM-CLI-001"), std::string::npos);
  EXPECT_NE(sarif.find("partialFingerprints"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, IntegrityFilter) {
  auto root = makeFixture("kagami_cli_filter");
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeCliStub(1)));
  auto options = makeOptions(root, "json", 4);
  auto result = analyzeDir(options, registry);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 0u);
  EXPECT_EQ(result.defectsFiltered, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  EXPECT_EQ(json.find("KGM-CLI-001"), std::string::npos);
  EXPECT_NE(json.find("defects"), std::string::npos);
  EXPECT_NE(json.find("good"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, InvalidIntegrity) {
  auto root = makeFixture("kagami_cli_invalid_integrity");
  CheckerRegistry empty;
  for (int value : {0, 5}) {
    auto options = makeOptions(root, "json", value);
    auto result = analyzeDir(options, empty);
    EXPECT_EQ(result.exitCode, 3);
    EXPECT_EQ(result.error, "min-integrity must be in 1..4");
    EXPECT_TRUE(result.reportPath.empty());
    EXPECT_EQ(result.functionsAnalyzed, 0u);
  }
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, UsageErrors) {
  auto root = makeFixture("kagami_cli_usage");
  CheckerRegistry empty;

  AnalyzeOptions noDir;
  noDir.out = (root / "reports" / "report.json").generic_string();
  auto missingDir = analyzeDir(noDir, empty);
  EXPECT_EQ(missingDir.exitCode, 3);
  EXPECT_NE(missingDir.error.find("scan directory required"), std::string::npos);

  auto noOut = makeOptions(root, "json");
  noOut.out.clear();
  auto missingOut = analyzeDir(noOut, empty);
  EXPECT_EQ(missingOut.exitCode, 3);
  EXPECT_NE(missingOut.error.find("output path required"), std::string::npos);

  auto badFormat = makeOptions(root, "xml");
  auto invalidFormat = analyzeDir(badFormat, empty);
  EXPECT_EQ(invalidFormat.exitCode, 3);
  EXPECT_NE(invalidFormat.error.find("unknown report format"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, EmptyDirectoryAnalysisError) {
  auto root = std::filesystem::temp_directory_path() / "kagami_cli_empty_dir";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  CheckerRegistry empty;
  auto options = makeOptions(root, "json");
  options.gate.maxDefects = 0; // analysis error (2) takes precedence over gate failure (1)
  auto result = analyzeDir(options, empty);
  EXPECT_EQ(result.exitCode, 2);
  EXPECT_NE(result.error.find("no TU"), std::string::npos);
  EXPECT_TRUE(result.reportPath.empty());
  EXPECT_TRUE(result.gateOutput.empty());
  EXPECT_EQ(result.gateReportedDefects, 0u);
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, SaveFailure) {
  auto root = makeFixture("kagami_cli_save_failure");
  writeFile(root / "blocker", "not a directory");
  CheckerRegistry empty;
  auto options = makeOptions(root, "json");
  options.out = (root / "blocker" / "report.json").generic_string();
  auto result = analyzeDir(options, empty);
  EXPECT_EQ(result.exitCode, 2);
  EXPECT_NE(result.error.find("cannot create"), std::string::npos);
  EXPECT_TRUE(result.reportPath.empty());
  std::filesystem::remove_all(root);
}

TEST(CliAnalyze, QualityGateExitCodes) {
  struct Case {
    Impact impact;
    int integrity;
    int maxDefects;
    int maxHigh;
    int maxIntegrity3;
    int expectedExit;
    size_t expectedDefects;
    size_t expectedHigh;
    size_t expectedIntegrity3;
    const char* expectedText;
  };
  const Case cases[] = {
      {Impact::Low, 1, -1, -1, -1, 0, 0, 0, 0, ""},
      {Impact::Low, 1, 0, -1, -1, 1, 1, 0, 0, "gate failed:\ndefects: 1 > limit 0\n"},
      {Impact::Low, 1, 1, -1, -1, 0, 1, 0, 0, "gate passed: defects=1 high=0 integrity3=0\n"},
      {Impact::High, 4, -1, 0, -1, 1, 1, 1, 1, "gate failed:\nhigh: 1 > limit 0\n"},
      {Impact::High, 4, -1, 1, -1, 0, 1, 1, 1, "gate passed: defects=1 high=1 integrity3=1\n"},
      {Impact::Low, 3, -1, -1, 0, 1, 1, 0, 1, "gate failed:\nintegrity3: 1 > limit 0\n"},
      {Impact::High, 4, 0, 0, 0, 1, 1, 1, 1,
       "gate failed:\ndefects: 1 > limit 0\nhigh: 1 > limit 0\nintegrity3: 1 > limit 0\n"},
      {Impact::Low, 1, -2, -1, -1, 3, 0, 0, 0, "gate limits must be -1 or >=0"},
  };
  const size_t count = sizeof(cases) / sizeof(cases[0]);
  for (size_t i = 0; i < count; ++i) {
    const auto& c = cases[i];
    auto root = makeFixture("kagami_cli_gate_" + std::to_string(i));
    CheckerRegistry registry;
    ASSERT_TRUE(registry.add(makeCliStub(c.integrity, c.impact)));
    auto options = makeOptions(root, "json");
    options.gate.maxDefects = c.maxDefects;
    options.gate.maxHighDefects = c.maxHigh;
    options.gate.maxIntegrity3Defects = c.maxIntegrity3;
    auto result = analyzeDir(options, registry);
    EXPECT_EQ(result.exitCode, c.expectedExit) << "case " << i;
    EXPECT_EQ(result.gateReportedDefects, c.expectedDefects) << "case " << i;
    EXPECT_EQ(result.gateHighDefects, c.expectedHigh) << "case " << i;
    EXPECT_EQ(result.gateIntegrity3Defects, c.expectedIntegrity3) << "case " << i;
    if (c.expectedExit == 0 || c.expectedExit == 1) {
      EXPECT_EQ(result.reportPath, options.out);
      ASSERT_TRUE(std::filesystem::exists(options.out));
      if (*c.expectedText)
        EXPECT_NE(result.gateOutput.find(c.expectedText), std::string::npos);
      else
        EXPECT_TRUE(result.gateOutput.empty());
    } else {
      EXPECT_TRUE(result.reportPath.empty());
      EXPECT_NE(result.error.find(c.expectedText), std::string::npos);
    }
    std::filesystem::remove_all(root);
  }

  kagami::report::Report empty;
  GateOptions none;
  auto noGate = evaluateGate(empty, none);
  EXPECT_EQ(noGate.exitCode, 0);
  EXPECT_TRUE(noGate.output.empty());

  GateOptions invalid;
  invalid.maxDefects = -2;
  auto invalidGate = evaluateGate(empty, invalid);
  EXPECT_EQ(invalidGate.exitCode, 3);
  EXPECT_EQ(invalidGate.error, "gate limits must be -1 or >=0");

  kagami::report::Report broken;
  broken.error = "report error";
  auto brokenGate = evaluateGate(broken, none);
  EXPECT_EQ(brokenGate.exitCode, 2);
  EXPECT_EQ(brokenGate.error, "report error");
}

TEST(CliAnalyze, CiRecipes) {
  const char* names[] = {"github", "jenkins", "azure", "gitlab"};
  const char* headers[] = {"GitHub Actions", "Jenkins pipeline", "Azure DevOps", "GitLab CI"};
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
    auto result = ciRecipe(names[i]);
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_NE(result.output.find(headers[i]), std::string::npos);
    EXPECT_NE(result.output.find("kagami analyze"), std::string::npos);
    EXPECT_NE(result.output.find("sarif"), std::string::npos);
    EXPECT_NE(result.output.find("1=gate failure"), std::string::npos);
  }
  auto unknown = ciRecipe("unknown");
  EXPECT_EQ(unknown.exitCode, 3);
  EXPECT_NE(unknown.error.find("unknown CI recipe"), std::string::npos);
  auto empty = ciRecipe("");
  EXPECT_EQ(empty.exitCode, 3);
  EXPECT_NE(empty.error.find("unknown CI recipe"), std::string::npos);
}

TEST(CliAnalyze, DiffAwareFilters) {
  kagami::report::Report lineReport;
  lineReport.defectsReported = 4;
  std::vector<analysis::Defect> lineDefects;
  lineDefects.push_back(makeDiffDefect("df-in", "foo", "src/a.c", 15, true));
  lineDefects.push_back(makeDiffDefect("df-out", "foo", "src/a.c", 99, true));
  lineDefects.push_back(makeDiffDefect("df-fallback", "foo", "src/a.c", 15, false));
  lineDefects.push_back(makeDiffDefect("df-invalid", "foo", "src/a.c", 0, true));
  lineReport.results = {makeDiffResult("src/a.c", "foo", std::move(lineDefects))};

  DiffAwareOptions line;
  line.ref = "refs/heads/main";
  line.hunks = {makeLineHunk("src/a.c", 10, 20)};
  auto filtered = filterDiffAware(lineReport, line);
  EXPECT_EQ(filtered.exitCode, 0);
  EXPECT_EQ(filtered.defectsFiltered, 2u);
  EXPECT_EQ(filtered.output, "diff-aware: reported=2 filtered=2\n");
  EXPECT_EQ(lineReport.defectsReported, 2u);
  const std::string json = kagami::report::reportToJson(lineReport);
  EXPECT_NE(json.find("df-in"), std::string::npos);
  EXPECT_NE(json.find("df-fallback"), std::string::npos);
  EXPECT_EQ(json.find("df-out"), std::string::npos);
  EXPECT_EQ(json.find("df-invalid"), std::string::npos);

  // Event locations take precedence over the primary location in both
  // directions; the hunk end line is inclusive.
  kagami::report::Report priorityReport;
  priorityReport.defectsReported = 3;
  auto priority = makeDiffDefect("df-event-priority", "foo", "src/a.c", 99, true);
  priority.location = {"src/a.c", 15, 1}; // primary is inside, event is outside
  auto end = makeDiffDefect("df-event-end", "foo", "src/a.c", 20, true);
  end.location = {"src/a.c", 99, 1}; // primary is outside, event is inside
  std::vector<analysis::Defect> priorityDefects;
  priorityDefects.push_back(std::move(priority));
  priorityDefects.push_back(std::move(end));
  priorityDefects.push_back(makeDiffDefect("df-outside", "foo", "src/a.c", 21, false));
  priorityReport.results = {makeDiffResult("src/a.c", "foo", std::move(priorityDefects))};
  auto priorityResult = filterDiffAware(priorityReport, line);
  EXPECT_EQ(priorityResult.exitCode, 0);
  EXPECT_EQ(priorityResult.defectsFiltered, 2u);
  EXPECT_EQ(priorityResult.output, "diff-aware: reported=1 filtered=2\n");
  EXPECT_EQ(priorityReport.defectsReported, 1u);
  const std::string priorityJson = kagami::report::reportToJson(priorityReport);
  EXPECT_NE(priorityJson.find("df-event-end"), std::string::npos);
  EXPECT_EQ(priorityJson.find("df-event-priority"), std::string::npos);
  EXPECT_EQ(priorityJson.find("df-outside"), std::string::npos);

  kagami::report::Report functionReport;
  functionReport.defectsReported = 3;
  std::vector<analysis::Defect> fooDefects;
  fooDefects.push_back(makeDiffDefect("df-foo-1", "foo", "src/a.c", 15, true));
  fooDefects.push_back(makeDiffDefect("df-foo-2", "foo", "src/a.c", 99, true));
  std::vector<analysis::Defect> barDefects;
  barDefects.push_back(makeDiffDefect("df-bar", "bar", "src/a.c", 15, true));
  std::vector<analysis::Defect> otherDefects;
  otherDefects.push_back(makeDiffDefect("df-other-file", "foo", "src/b.c", 15, true));
  functionReport.results = {
      makeDiffResult("src/a.c", "foo", std::move(fooDefects)),
      makeDiffResult("src/a.c", "bar", std::move(barDefects)),
      makeDiffResult("src/b.c", "foo", std::move(otherDefects)),
  };

  DiffAwareOptions functionOptions;
  functionOptions.functionScope = true;
  functionOptions.hunks = {makeFunctionHunk("src/a.c", "foo")};
  auto functionFiltered = filterDiffAware(functionReport, functionOptions);
  EXPECT_EQ(functionFiltered.exitCode, 0);
  EXPECT_EQ(functionFiltered.defectsFiltered, 2u);
  EXPECT_EQ(functionFiltered.output, "diff-aware: reported=2 filtered=2\n");
  EXPECT_EQ(functionReport.defectsReported, 2u);
  const std::string functionJson = kagami::report::reportToJson(functionReport);
  EXPECT_NE(functionJson.find("df-foo-1"), std::string::npos);
  EXPECT_NE(functionJson.find("df-foo-2"), std::string::npos);
  EXPECT_EQ(functionJson.find("df-bar"), std::string::npos);
  EXPECT_EQ(functionJson.find("df-other-file"), std::string::npos);

  kagami::report::Report noOpReport;
  noOpReport.defectsReported = 1;
  std::vector<analysis::Defect> noOpDefects;
  noOpDefects.push_back(makeDiffDefect("df-noop", "foo", "src/a.c", 15, false));
  noOpReport.results = {makeDiffResult("src/a.c", "foo", std::move(noOpDefects))};
  DiffAwareOptions none;
  auto noOp = filterDiffAware(noOpReport, none);
  EXPECT_EQ(noOp.exitCode, 0);
  EXPECT_TRUE(noOp.output.empty());
  EXPECT_EQ(noOpReport.defectsReported, 1u);

  kagami::report::Report empty;
  DiffAwareOptions missingRef;
  missingRef.ref = "main";
  auto missingRefResult = filterDiffAware(empty, missingRef);
  EXPECT_EQ(missingRefResult.exitCode, 3);
  EXPECT_EQ(missingRefResult.error, "diff-aware hunks required in v0");

  DiffAwareOptions missingFunction;
  missingFunction.functionScope = true;
  auto missingFunctionResult = filterDiffAware(empty, missingFunction);
  EXPECT_EQ(missingFunctionResult.exitCode, 3);
  EXPECT_EQ(missingFunctionResult.error, "diff-aware function hunks required in v0");

  DiffAwareOptions badFile;
  badFile.hunks = {kagami::cli::DiffHunk{}};
  auto badFileResult = filterDiffAware(empty, badFile);
  EXPECT_EQ(badFileResult.exitCode, 3);
  EXPECT_EQ(badFileResult.error, "diff hunk file required");

  DiffAwareOptions badRange;
  badRange.hunks = {makeLineHunk("a.c", 10, 5)};
  auto badRangeResult = filterDiffAware(empty, badRange);
  EXPECT_EQ(badRangeResult.exitCode, 3);
  EXPECT_EQ(badRangeResult.error, "invalid diff hunk range");

  DiffAwareOptions badFunction;
  badFunction.functionScope = true;
  badFunction.hunks = {makeFunctionHunk("a.c", "")};
  auto badFunctionResult = filterDiffAware(empty, badFunction);
  EXPECT_EQ(badFunctionResult.exitCode, 3);
  EXPECT_EQ(badFunctionResult.error, "diff-aware function hunk requires function");

  kagami::report::Report broken;
  broken.error = "report error";
  auto brokenResult = filterDiffAware(broken, line);
  EXPECT_EQ(brokenResult.exitCode, 2);
  EXPECT_EQ(brokenResult.error, "report error");
}

TEST(CliAnalyze, DiffAwareAnalyzeIntegration) {
  auto root = makeFixture("kagami_cli_diff_aware_integration");
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeDiffStub()));
  auto options = makeOptions(root, "json");
  options.diffAware.ref = "refs/heads/main";
  options.diffAware.hunks = {makeLineHunk("src/a.c", 10, 20)};
  options.gate.maxHighDefects = 0; // diff filtering happens before the T-62 gate
  auto result = analyzeDir(options, registry);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  EXPECT_EQ(result.defectsFiltered, 0u);
  EXPECT_EQ(result.defectsDiffFiltered, 1u);
  EXPECT_EQ(result.diffOutput, "diff-aware: reported=1 filtered=1\n");
  EXPECT_EQ(result.gateOutput, "gate passed: defects=1 high=0 integrity3=0\n");
  EXPECT_EQ(result.gateHighDefects, 0u);
  EXPECT_EQ(result.gateIntegrity3Defects, 0u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  // T-55 canonicalization clears run-local IDs; the stable checker and event
  // locations are the integration-level identity assertions.
  EXPECT_NE(json.find("KGM-CLI-DIFF-001"), std::string::npos) << json;
  EXPECT_NE(json.find("src/a.c:15"), std::string::npos) << json;
  EXPECT_EQ(json.find("src/a.c:99"), std::string::npos);
  std::filesystem::remove_all(root);
}
