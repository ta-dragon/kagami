// tests/report_json_test.cpp — Report.JSON (T-56).

#include "report/json.h"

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

Defect makeDefect(int integrity, const std::string& id) {
  Defect defect;
  defect.id = id;
  defect.fingerprint = "fp-" + id;
  defect.checker.id = "KGM-TEST-001";
  defect.checker.name = "STUB";
  defect.integrity = integrity;
  defect.impact = integrity >= 3 ? Impact::High : Impact::Low;
  defect.state = DefectState::New;
  defect.occurrenceCount = 1;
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

DefectRecord makeRecord(const std::string& id, int integrity, const std::string& impact) {
  DefectRecord record;
  record.id = id;
  record.snapshotId = "snap-a";
  record.fingerprint = "fp-" + id;
  record.checkerId = "KGM-NUL-001";
  record.integrity = integrity;
  record.impact = impact;
  record.state = "new";
  record.firstSnapshotId = "first-" + id;
  record.lastSnapshotId = "last-" + id;
  record.occurrenceCount = 2;
  return record;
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

TEST(ReportJson, FieldSchema) {
  Defect defect;
  defect.id = "df-018f3c";
  defect.fingerprint = "9f2ac4e7";
  defect.checker.id = "KGM-NUL-001";
  defect.checker.name = "FORWARD_NULL";
  defect.taxonomy.cwe = {476};
  defect.integrity = 4;
  defect.impact = Impact::High;
  defect.state = DefectState::New;
  defect.firstSnapshot = "snap-first";
  defect.lastSnapshot = "snap-last";
  defect.occurrenceCount = 3;
  defect.location.file = "src/core/parser.c";
  defect.location.line = 142;
  defect.location.column = 9;
  defect.function = "parse_header";

  DefectEvent event;
  event.seq = 1;
  event.kind = "assign";
  event.symbol = "p";
  event.value = "NULL";
  event.loc.file = "parser.c";
  event.loc.line = 130;
  defect.events = {event};
  defect.notes = {"note \"quoted\""};

  std::vector<AnalysisResult> input = {makeResult("src/core/parser.c", "parse_header", {defect})};
  ReportOptions options;
  auto report = makeReport(input, options);
  ASSERT_TRUE(report.error.empty()) << report.error;
  EXPECT_EQ(report.defectsReported, 1u);
  EXPECT_EQ(report.defectsFiltered, 0u);
  const std::string json = reportToJson(report);
  ASSERT_FALSE(json.empty());
  ASSERT_EQ(json.front(), '[');
  ASSERT_EQ(json.back(), ']');

  const auto idPos = json.find("\"id\"");
  ASSERT_NE(idPos, std::string::npos);
  const auto fingerprintPos = json.find("\"fingerprint\"");
  const auto checkerPos = json.find("\"checker\"");
  const auto taxonomyPos = json.find("\"taxonomy\"");
  const auto integrityPos = json.find("\"integrity\"");
  const auto impactPos = json.find("\"impact\"");
  const auto statePos = json.find("\"state\"");
  const auto firstPos = json.find("\"firstSnapshot\"");
  const auto lastPos = json.find("\"lastSnapshot\"");
  const auto occurrencePos = json.find("\"occurrenceCount\"");
  const auto locationPos = json.find("\"location\"");
  const auto functionPos = json.rfind("\"function\"");
  const auto eventsPos = json.find("\"events\"");
  const auto notesPos = json.find("\"notes\"");
  ASSERT_NE(fingerprintPos, std::string::npos);
  ASSERT_NE(checkerPos, std::string::npos);
  ASSERT_NE(taxonomyPos, std::string::npos);
  ASSERT_NE(integrityPos, std::string::npos);
  ASSERT_NE(impactPos, std::string::npos);
  ASSERT_NE(statePos, std::string::npos);
  ASSERT_NE(firstPos, std::string::npos);
  ASSERT_NE(lastPos, std::string::npos);
  ASSERT_NE(occurrencePos, std::string::npos);
  ASSERT_NE(locationPos, std::string::npos);
  ASSERT_NE(functionPos, std::string::npos);
  ASSERT_NE(eventsPos, std::string::npos);
  ASSERT_NE(notesPos, std::string::npos);
  EXPECT_LT(idPos, fingerprintPos);
  EXPECT_LT(fingerprintPos, checkerPos);
  EXPECT_LT(checkerPos, taxonomyPos);
  EXPECT_LT(taxonomyPos, integrityPos);
  EXPECT_LT(integrityPos, impactPos);
  EXPECT_LT(impactPos, statePos);
  EXPECT_LT(statePos, firstPos);
  EXPECT_LT(firstPos, lastPos);
  EXPECT_LT(lastPos, occurrencePos);
  EXPECT_LT(occurrencePos, locationPos);
  EXPECT_LT(locationPos, functionPos);
  EXPECT_LT(functionPos, eventsPos);
  EXPECT_LT(eventsPos, notesPos);

  EXPECT_NE(json.find("df-018f3c"), std::string::npos);
  EXPECT_NE(json.find("KGM-NUL-001"), std::string::npos);
  EXPECT_NE(json.find("476"), std::string::npos);
  EXPECT_NE(json.find("parse_header"), std::string::npos);
  EXPECT_NE(json.find("assign"), std::string::npos);
  EXPECT_NE(json.find("quoted"), std::string::npos);
}

TEST(ReportJson, IntegrityFilterBoundaries) {
  std::vector<AnalysisResult> input = {makeResult(
      "a.c", "fn", {makeDefect(1, "df-1"), makeDefect(3, "df-3"), makeDefect(4, "df-4")})};
  ReportOptions options;
  options.minIntegrity = 3;
  auto report = makeReport(input, options);
  ASSERT_TRUE(report.error.empty()) << report.error;
  EXPECT_EQ(report.defectsFiltered, 1u);
  EXPECT_EQ(report.defectsReported, 2u);
  std::string json = reportToJson(report);
  EXPECT_EQ(json.find("df-1"), std::string::npos);
  EXPECT_NE(json.find("df-3"), std::string::npos);
  EXPECT_NE(json.find("df-4"), std::string::npos);

  options.minIntegrity = 4;
  auto high = makeReport(input, options);
  ASSERT_TRUE(high.error.empty()) << high.error;
  EXPECT_EQ(high.defectsFiltered, 2u);
  EXPECT_EQ(high.defectsReported, 1u);
  json = reportToJson(high);
  EXPECT_EQ(json.find("df-1"), std::string::npos);
  EXPECT_EQ(json.find("df-3"), std::string::npos);
  EXPECT_NE(json.find("df-4"), std::string::npos);

  options.minIntegrity = 1;
  auto all = makeReport(input, options);
  ASSERT_TRUE(all.error.empty()) << all.error;
  EXPECT_EQ(all.defectsFiltered, 0u);
  EXPECT_EQ(all.defectsReported, 3u);
  json = reportToJson(all);
  EXPECT_NE(json.find("df-1"), std::string::npos);
  EXPECT_NE(json.find("df-3"), std::string::npos);
  EXPECT_NE(json.find("df-4"), std::string::npos);
}

TEST(ReportJson, InvalidIntegrity) {
  std::vector<AnalysisResult> input = {makeResult("a.c", "fn", {makeDefect(4, "df-4")})};
  for (int value : {0, 5}) {
    ReportOptions options;
    options.minIntegrity = value;
    auto report = makeReport(input, options);
    EXPECT_NE(report.error.find("1..4"), std::string::npos);
    EXPECT_TRUE(reportToJson(report).empty());
    EXPECT_EQ(report.defectsReported, 0u);
    EXPECT_EQ(report.defectsFiltered, 0u);
  }
}

TEST(ReportJson, DeterministicResultOrder) {
  std::vector<AnalysisResult> input = {
      makeResult("z.c", "z", {makeDefect(4, "df-z")}),
      makeResult("a.c", "a", {makeDefect(4, "df-a")}),
  };
  ReportOptions options;
  auto first = makeReport(input, options);
  ASSERT_TRUE(first.error.empty()) << first.error;
  const std::string firstJson = reportToJson(first);
  std::reverse(input.begin(), input.end());
  auto second = makeReport(input, options);
  ASSERT_TRUE(second.error.empty()) << second.error;
  EXPECT_EQ(firstJson, reportToJson(second));

  const auto aPos = firstJson.find("a.c");
  const auto zPos = firstJson.find("z.c");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(zPos, std::string::npos);
  EXPECT_LT(aPos, zPos); // canonical file/function ordering
}

TEST(ReportJson, EmptyReport) {
  auto root = std::filesystem::temp_directory_path() / "kagami_report_empty";
  std::filesystem::remove_all(root);
  std::vector<AnalysisResult> empty;
  ReportOptions options;
  auto report = makeReport(empty, options);
  ASSERT_TRUE(report.error.empty()) << report.error;
  EXPECT_TRUE(report.results.empty());
  EXPECT_EQ(reportToJson(report), "[]");

  const std::string path = (root / "nested" / "empty.json").string();
  std::string error;
  ASSERT_TRUE(saveReport(path, report, error)) << error;
  EXPECT_EQ(readFile(root / "nested" / "empty.json"), "[]");
  std::filesystem::remove_all(root);
}

TEST(ReportJson, StoreSubsetRoundTrip) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto high = makeRecord("df-high", 4, "High");
  auto low = makeRecord("df-low", 1, "Low");
  ASSERT_TRUE(store.ensureSnapshot("snap-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(high)) << store.error;
  ASSERT_TRUE(store.insertDefect(low)) << store.error;

  ReportOptions options;
  options.snapshotId = "snap-a";
  options.minIntegrity = 3;
  auto report = makeReport(store, options);
  ASSERT_TRUE(report.error.empty()) << report.error;
  EXPECT_EQ(report.defectsFiltered, 1u);
  EXPECT_EQ(report.defectsReported, 1u);
  ASSERT_EQ(report.results.size(), 1u);
  const std::string json = reportToJson(report);
  EXPECT_NE(json.find("df-high"), std::string::npos);
  EXPECT_EQ(json.find("df-low"), std::string::npos);
  EXPECT_NE(json.find("KGM-NUL-001"), std::string::npos);
  EXPECT_NE(json.find("High"), std::string::npos);

  options.snapshotId.clear();
  options.minIntegrity = 1;
  auto all = makeReport(store, options);
  ASSERT_TRUE(all.error.empty()) << all.error;
  EXPECT_EQ(all.defectsReported, 2u);
  EXPECT_EQ(all.defectsFiltered, 0u);
}

TEST(ReportJson, ClosedStore) {
  Store store;
  ReportOptions options;
  options.snapshotId = "snap-closed";
  auto report = makeReport(store, options);
  EXPECT_NE(report.error.find("not open"), std::string::npos);
  EXPECT_TRUE(reportToJson(report).empty());
}

TEST(ReportJson, SaveFailure) {
  auto root = std::filesystem::temp_directory_path() / "kagami_report_save_failure";
  std::filesystem::remove_all(root);
  writeFile(root / "blocker", "not a directory");
  std::vector<AnalysisResult> empty;
  ReportOptions options;
  auto report = makeReport(empty, options);
  ASSERT_TRUE(report.error.empty()) << report.error;

  std::string error;
  EXPECT_FALSE(saveReport((root / "blocker" / "report.json").string(), report, error));
  EXPECT_NE(error.find("cannot create"), std::string::npos);
  std::filesystem::remove_all(root);
}
