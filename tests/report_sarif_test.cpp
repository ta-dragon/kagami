// tests/report_sarif_test.cpp — Report.Sarif (T-57).

#include "report/sarif.h"

#include "backend/fingerprint.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace kagami::analysis;
using namespace kagami::backend;
using namespace kagami::report;

namespace {

Defect makeSarifDefect(const std::string& id, const std::string& checker,
                       Impact impact = Impact::High, const std::string& fingerprint = "fp-stable") {
  Defect defect;
  defect.id = id; // run-local id is not used by SARIF result identity
  defect.fingerprint = fingerprint;
  defect.checker.id = checker;
  defect.checker.name = "FORWARD_NULL";
  defect.taxonomy.cwe = {476};
  defect.taxonomy.standards = {{"MISRA", {"Rule 1"}}};
  defect.integrity = 4;
  defect.impact = impact;
  defect.state = DefectState::New;
  defect.occurrenceCount = 1;
  defect.location.file = "src/a.c";
  defect.location.line = 10;
  defect.location.column = 2;
  defect.function = "parse_header";
  defect.notes = {"z note", "a note"};

  DefectEvent later;
  later.seq = 2;
  later.kind = "deref";
  later.symbol = "p";
  later.value = "null";
  later.hasTaken = true;
  later.taken = true;
  later.loc.file = "src/a.c";
  later.loc.line = 11;
  later.loc.column = 3;
  DefectEvent earlier;
  earlier.seq = 1;
  earlier.kind = "assign";
  earlier.symbol = "p";
  earlier.value = "NULL";
  earlier.loc.file = "src/a.c";
  earlier.loc.line = 10;
  earlier.loc.column = 2;
  defect.events = {later, earlier}; // deliberately not seq order
  return defect;
}

AnalysisResult makeResult(const std::string& file, const std::string& function,
                          std::vector<Defect> defects = {}) {
  AnalysisResult result;
  result.file = file;
  result.function = function;
  result.defects = std::move(defects);
  return result;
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

} // namespace

TEST(ReportSarif, SarifStructure) {
  auto defect = makeSarifDefect("df-1", "KGM-NUL-001");
  std::vector<AnalysisResult> input = {makeResult("src/a.c", "parse_header", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;

  SarifOptions options;
  options.snapshotId = "snap-1";
  options.toolName = "KAGAMI_TEST";
  options.toolVersion = "1.2.3";
  auto sarif = sarifToJson(report, options);
  ASSERT_TRUE(sarif.error.empty()) << sarif.error;
  EXPECT_EQ(sarif.rules, 1u);
  EXPECT_EQ(sarif.results, 1u);
  const std::string& json = sarif.json;
  ASSERT_FALSE(json.empty());
  ASSERT_EQ(json.front(), '{');
  ASSERT_EQ(json.back(), '}');

  EXPECT_NE(json.find("\"version\":\"2.1.0\""), std::string::npos);
  EXPECT_NE(json.find("sarif-2.1.0.json"), std::string::npos);
  EXPECT_NE(json.find("KAGAMI_TEST"), std::string::npos);
  EXPECT_NE(json.find("1.2.3"), std::string::npos);
  EXPECT_NE(json.find("snap-1"), std::string::npos);
  EXPECT_NE(json.find("automationDetails"), std::string::npos);
  EXPECT_NE(json.find("KGM-NUL-001"), std::string::npos);
  EXPECT_NE(json.find("FORWARD_NULL"), std::string::npos);
  EXPECT_NE(json.find("shortDescription"), std::string::npos);
  EXPECT_NE(json.find("476"), std::string::npos);
  EXPECT_NE(json.find("MISRA"), std::string::npos);
  EXPECT_NE(json.find("Rule 1"), std::string::npos);
  EXPECT_NE(json.find("\"fixable\":false"), std::string::npos);
  EXPECT_NE(json.find("\"ruleId\":\"KGM-NUL-001\",\"level\":\"error\""), std::string::npos);
  EXPECT_NE(json.find("relatedLocations"), std::string::npos);
  EXPECT_NE(json.find("codeFlows"), std::string::npos);
  EXPECT_NE(json.find("threadFlows"), std::string::npos);
  EXPECT_NE(json.find("partialFingerprints"), std::string::npos);
  EXPECT_NE(json.find("kagami/v2"), std::string::npos);
  EXPECT_NE(json.find("fp-stable"), std::string::npos);
  EXPECT_NE(json.find("suppressions\":[\]"), std::string::npos);
  EXPECT_NE(json.find("properties\":{\"state\":\"new\""), std::string::npos);
  EXPECT_NE(json.find("fixes\":[\]"), std::string::npos);
  EXPECT_NE(json.find("src/a.c"), std::string::npos);
  EXPECT_NE(json.find("startLine"), std::string::npos);
  EXPECT_NE(json.find("startColumn"), std::string::npos);
  EXPECT_NE(json.find("a note; z note"), std::string::npos);

  const auto versionPos = json.find("\"version\"");
  const auto schemaPos = json.find("\"$schema\"");
  const auto runsPos = json.find("\"runs\"");
  const auto toolPos = json.find("\"tool\"");
  const auto automationPos = json.find("automationDetails");
  const auto resultsPos = json.find("\"results\"");
  ASSERT_NE(versionPos, std::string::npos);
  ASSERT_NE(schemaPos, std::string::npos);
  ASSERT_NE(runsPos, std::string::npos);
  ASSERT_NE(toolPos, std::string::npos);
  ASSERT_NE(automationPos, std::string::npos);
  ASSERT_NE(resultsPos, std::string::npos);
  EXPECT_LT(versionPos, schemaPos);
  EXPECT_LT(schemaPos, runsPos);
  EXPECT_LT(runsPos, toolPos);
  EXPECT_LT(toolPos, automationPos);
  EXPECT_LT(automationPos, resultsPos);

  const auto firstEvent = json.find("1:assign");
  const auto secondEvent = json.find("2:deref");
  ASSERT_NE(firstEvent, std::string::npos);
  ASSERT_NE(secondEvent, std::string::npos);
  EXPECT_LT(firstEvent, secondEvent); // events are emitted in seq order
}

TEST(ReportSarif, ImpactLevels) {
  auto high = makeSarifDefect("df-high", "KGM-HIGH", Impact::High, "fp-high");
  auto medium = makeSarifDefect("df-medium", "KGM-MED", Impact::Medium, "fp-medium");
  auto low = makeSarifDefect("df-low", "KGM-LOW", Impact::Low, "fp-low");
  high.events.clear();
  medium.events.clear();
  low.events.clear();
  high.location = {};
  medium.location = {};
  low.location = {};
  std::vector<AnalysisResult> input = {makeResult("a.c", "fn", {high, medium, low})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;
  auto sarif = sarifToJson(report);
  ASSERT_TRUE(sarif.error.empty()) << sarif.error;
  EXPECT_EQ(sarif.rules, 3u);
  EXPECT_EQ(sarif.results, 3u);
  EXPECT_NE(sarif.json.find("\"ruleId\":\"KGM-HIGH\",\"level\":\"error\""), std::string::npos);
  EXPECT_NE(sarif.json.find("\"ruleId\":\"KGM-MED\",\"level\":\"warning\""), std::string::npos);
  EXPECT_NE(sarif.json.find("\"ruleId\":\"KGM-LOW\",\"level\":\"note\""), std::string::npos);
}

TEST(ReportSarif, FingerprintFallback) {
  auto defect = makeSarifDefect("df-fp", "KGM-NUL-001");
  defect.fingerprint.clear();
  defect.events.clear();
  defect.notes.clear();
  const std::string expected = fingerprintOf(defect);
  ASSERT_EQ(expected.size(), 40u);

  std::vector<AnalysisResult> input = {makeResult("a.c", "fn", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;
  auto sarif = sarifToJson(report);
  ASSERT_TRUE(sarif.error.empty()) << sarif.error;
  EXPECT_NE(sarif.json.find("\"kagami/v2\":\"" + expected + "\""), std::string::npos);
}

TEST(ReportSarif, DeterministicEventOrder) {
  auto a = makeSarifDefect("df-a", "KGM-NUL-001", Impact::High, "fp-same");
  auto b = a;
  b.id = "df-b-run-local";
  b.firstSnapshot = "first-b";
  b.lastSnapshot = "last-b";
  std::reverse(b.events.begin(), b.events.end());

  ReportOptions reportOptions;
  auto reportA = makeReport({makeResult("a.c", "fn", {a})}, reportOptions);
  auto reportB = makeReport({makeResult("a.c", "fn", {b})}, reportOptions);
  ASSERT_TRUE(reportA.error.empty()) << reportA.error;
  ASSERT_TRUE(reportB.error.empty()) << reportB.error;
  auto sarifA = sarifToJson(reportA);
  auto sarifB = sarifToJson(reportB);
  ASSERT_TRUE(sarifA.error.empty()) << sarifA.error;
  ASSERT_TRUE(sarifB.error.empty()) << sarifB.error;
  EXPECT_EQ(sarifA.rules, sarifB.rules);
  EXPECT_EQ(sarifA.results, sarifB.results);
  EXPECT_EQ(sarifA.json, sarifB.json);
}

TEST(ReportSarif, DuplicateRulesDeterministic) {
  auto a = makeSarifDefect("df-a", "KGM-DUP", Impact::High, "fp-a");
  auto b = a;
  b.id = "df-b";
  b.taxonomy.cwe = {999};
  b.integrity = 1;
  b.impact = Impact::Low;
  a.events.clear();
  b.events.clear();
  a.location = {};
  b.location = {};

  ReportOptions reportOptions;
  auto reportA = makeReport({makeResult("a.c", "fn", {a, b})}, reportOptions);
  auto reportB = makeReport({makeResult("a.c", "fn", {b, a})}, reportOptions);
  ASSERT_TRUE(reportA.error.empty()) << reportA.error;
  ASSERT_TRUE(reportB.error.empty()) << reportB.error;
  auto sarifA = sarifToJson(reportA);
  auto sarifB = sarifToJson(reportB);
  ASSERT_TRUE(sarifA.error.empty()) << sarifA.error;
  ASSERT_TRUE(sarifB.error.empty()) << sarifB.error;
  EXPECT_EQ(sarifA.rules, 1u);   // one rule per checker id
  EXPECT_EQ(sarifA.results, 2u); // duplicate defect results are preserved
  EXPECT_EQ(sarifA.rules, sarifB.rules);
  EXPECT_EQ(sarifA.results, sarifB.results);
  EXPECT_EQ(sarifA.json, sarifB.json);
}

TEST(ReportSarif, EmptyReportAndSave) {
  auto root = std::filesystem::temp_directory_path() / "kagami_sarif_empty";
  std::filesystem::remove_all(root);
  Report empty;
  SarifOptions options;
  options.snapshotId = "snap-empty";
  auto sarif = sarifToJson(empty, options);
  ASSERT_TRUE(sarif.error.empty()) << sarif.error;
  EXPECT_EQ(sarif.rules, 0u);
  EXPECT_EQ(sarif.results, 0u);
  EXPECT_NE(sarif.json.find("\"rules\":[]"), std::string::npos);
  EXPECT_NE(sarif.json.find("\"results\":[]"), std::string::npos);
  EXPECT_NE(sarif.json.find("snap-empty"), std::string::npos);

  const std::string path = (root / "nested" / "empty.sarif").string();
  std::string error;
  ASSERT_TRUE(saveSarif(path, empty, options, error)) << error;
  EXPECT_EQ(readFile(root / "nested" / "empty.sarif"), sarif.json);
  std::filesystem::remove_all(root);
}

TEST(ReportSarif, EmptyCheckerAndLocation) {
  Defect defect;
  defect.impact = Impact::Low;
  defect.fingerprint = "fp-empty";
  std::vector<AnalysisResult> input = {makeResult("empty.c", "fn", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;
  auto sarif = sarifToJson(report);
  ASSERT_TRUE(sarif.error.empty()) << sarif.error;
  EXPECT_EQ(sarif.rules, 1u);
  EXPECT_EQ(sarif.results, 1u);
  EXPECT_NE(sarif.json.find("\"ruleId\":\"KGM-UNKNOWN\",\"level\":\"note\""), std::string::npos);
  EXPECT_NE(sarif.json.find("locations\":[\]"), std::string::npos);
  EXPECT_NE(sarif.json.find("relatedLocations\":[\]"), std::string::npos);
  EXPECT_NE(sarif.json.find("codeFlows\":[\]"), std::string::npos);
  EXPECT_NE(sarif.json.find("fp-empty"), std::string::npos);
}

TEST(ReportSarif, ReportErrorAndSaveFailure) {
  Report bad;
  bad.error = "bad report";
  SarifOptions options;
  auto sarif = sarifToJson(bad, options);
  EXPECT_NE(sarif.error.find("bad report"), std::string::npos);
  EXPECT_TRUE(sarif.json.empty());

  auto root = std::filesystem::temp_directory_path() / "kagami_sarif_save_failure";
  std::filesystem::remove_all(root);
  writeFile(root / "blocker", "not a directory");
  Report empty;
  std::string error;
  EXPECT_FALSE(saveSarif((root / "blocker" / "report.sarif").string(), empty, options, error));
  EXPECT_NE(error.find("cannot create"), std::string::npos);
  std::filesystem::remove_all(root);
}
