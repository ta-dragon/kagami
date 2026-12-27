// tests/report_html_test.cpp — Report.Html (T-58).

#include "report/html.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace kagami::analysis;
using namespace kagami::report;

namespace {

Defect makeHtmlDefect(const std::string& id, const std::string& checker) {
  Defect defect;
  defect.id = id;
  defect.fingerprint = "fp-html";
  defect.checker.id = checker;
  defect.checker.name = "HTML_CHECKER";
  defect.taxonomy.cwe = {476};
  defect.taxonomy.standards = {{"MISRA", {"Rule 1"}}};
  defect.integrity = 4;
  defect.impact = Impact::High;
  defect.state = DefectState::New;
  defect.occurrenceCount = 1;
  defect.location.file = "src/a.c";
  defect.location.line = 10;
  defect.location.column = 2;
  defect.function = "parse_header";
  defect.notes = {"note"};

  DefectEvent event;
  event.seq = 1;
  event.kind = "assign";
  event.symbol = "p";
  event.value = "NULL";
  event.loc.file = "src/a.c";
  event.loc.line = 10;
  event.loc.column = 2;
  defect.events = {event};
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

TEST(ReportHtml, HtmlStructure) {
  auto defect = makeHtmlDefect("df-<html>&\"", "KGM-<NUL>-001");
  defect.checker.name = "FORWARD_<NULL>&\"";
  defect.location.file = "src/<a>&\".c";
  defect.function = "parse_<header>&";
  defect.notes = {"z <note> & \"quoted\"", "a 'note'"};
  std::vector<AnalysisResult> input = {makeResult("src/<a>&.c", "parse_<header>&", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;

  HtmlOptions options;
  options.title = "KAGAMI <Test> & \"Dashboard\"";
  options.snapshotId = "snap-<1>&";
  auto html = htmlToHtml(report, options);
  ASSERT_TRUE(html.error.empty()) << html.error;
  EXPECT_EQ(html.results, 1u);
  EXPECT_EQ(html.defects, 1u);
  ASSERT_FALSE(html.html.empty());
  EXPECT_NE(html.html.find("<!doctype html>"), std::string::npos);
  EXPECT_NE(html.html.find("<style>"), std::string::npos);
  EXPECT_NE(html.html.find("KAGAMI &lt;Test&gt; &amp; &quot;Dashboard&quot;"), std::string::npos);
  EXPECT_NE(html.html.find("snap-&lt;1&gt;&amp;"), std::string::npos);
  EXPECT_NE(html.html.find("Results: 1"), std::string::npos);
  EXPECT_NE(html.html.find("Defects: 1"), std::string::npos);
  EXPECT_NE(html.html.find("Filtered: 0"), std::string::npos);
  EXPECT_NE(html.html.find("defects"), std::string::npos);
  EXPECT_NE(html.html.find("events"), std::string::npos);
  EXPECT_NE(html.html.find("notes"), std::string::npos);
  EXPECT_NE(html.html.find("&lt;"), std::string::npos);
  EXPECT_NE(html.html.find("&amp;"), std::string::npos);
  EXPECT_NE(html.html.find("&quot;"), std::string::npos);
  EXPECT_NE(html.html.find("&#39;"), std::string::npos);
  EXPECT_EQ(html.html.find("src/<a>"), std::string::npos);
  EXPECT_NE(html.html.find("src/&lt;a&gt;"), std::string::npos);

  const auto doctypePos = html.html.find("<!doctype html>");
  const auto titlePos = html.html.find("<title>");
  const auto headerPos = html.html.find("<header>");
  const auto metricsPos = html.html.find("class=\"metrics\"");
  const auto resultPos = html.html.find("class=\"result\"");
  ASSERT_NE(doctypePos, std::string::npos);
  ASSERT_NE(titlePos, std::string::npos);
  ASSERT_NE(headerPos, std::string::npos);
  ASSERT_NE(metricsPos, std::string::npos);
  ASSERT_NE(resultPos, std::string::npos);
  EXPECT_LT(doctypePos, titlePos);
  EXPECT_LT(titlePos, headerPos);
  EXPECT_LT(headerPos, metricsPos);
  EXPECT_LT(metricsPos, resultPos);
}

TEST(ReportHtml, DeterministicCanonicalOrder) {
  auto a = makeHtmlDefect("df-a", "KGM-A");
  auto z = makeHtmlDefect("df-z", "KGM-Z");
  a.events.clear();
  z.events.clear();
  a.notes.clear();
  z.notes.clear();

  auto resultA = makeResult("b.c", "z", {z, a});
  auto resultB = makeResult("a.c", "a", {a, z});
  auto resultAReverse = makeResult("b.c", "z", {a, z});
  auto resultBReverse = makeResult("a.c", "a", {z, a});

  Report reportA;
  std::vector<AnalysisResult> inputsA;
  inputsA.push_back(resultA);
  inputsA.push_back(resultB);
  reportA.results = std::move(inputsA);
  Report reportB;
  std::vector<AnalysisResult> inputsB;
  inputsB.push_back(resultBReverse);
  inputsB.push_back(resultAReverse);
  reportB.results = std::move(inputsB);

  auto htmlA = htmlToHtml(reportA);
  auto htmlB = htmlToHtml(reportB);
  ASSERT_TRUE(htmlA.error.empty()) << htmlA.error;
  ASSERT_TRUE(htmlB.error.empty()) << htmlB.error;
  EXPECT_EQ(htmlA.results, 2u);
  EXPECT_EQ(htmlA.defects, 4u);
  EXPECT_EQ(htmlA.results, htmlB.results);
  EXPECT_EQ(htmlA.defects, htmlB.defects);
  EXPECT_EQ(htmlA.html, htmlB.html);

  const auto aPos = htmlA.html.find("a.c");
  const auto bPos = htmlA.html.find("b.c");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(bPos, std::string::npos);
  EXPECT_LT(aPos, bPos); // canonical file/function ordering is shared with JSON
}

TEST(ReportHtml, EmptyReportAndSave) {
  auto root = std::filesystem::temp_directory_path() / "kagami_html_empty";
  std::filesystem::remove_all(root);
  Report empty;
  HtmlOptions options;
  options.snapshotId = "snap-<empty>&";
  auto html = htmlToHtml(empty, options);
  ASSERT_TRUE(html.error.empty()) << html.error;
  EXPECT_EQ(html.results, 0u);
  EXPECT_EQ(html.defects, 0u);
  EXPECT_NE(html.html.find("Results: 0"), std::string::npos);
  EXPECT_NE(html.html.find("Defects: 0"), std::string::npos);
  EXPECT_NE(html.html.find("Filtered: 0"), std::string::npos);
  EXPECT_NE(html.html.find("snap-&lt;empty&gt;&amp;"), std::string::npos);

  const std::string path = (root / "nested" / "empty.html").string();
  std::string error;
  ASSERT_TRUE(saveHtml(path, empty, options, error)) << error;
  EXPECT_EQ(readFile(root / "nested" / "empty.html"), html.html);
  std::filesystem::remove_all(root);
}

TEST(ReportHtml, EmptyFunctionResult) {
  std::vector<AnalysisResult> input = {makeResult("empty.c", "fn", {})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;
  auto html = htmlToHtml(report);
  ASSERT_TRUE(html.error.empty()) << html.error;
  EXPECT_EQ(html.results, 1u);
  EXPECT_EQ(html.defects, 0u);
  EXPECT_NE(html.html.find("empty.c"), std::string::npos);
  EXPECT_NE(html.html.find("fn"), std::string::npos);
  EXPECT_NE(html.html.find("defects"), std::string::npos);
  EXPECT_NE(html.html.find("[]"), std::string::npos);
}

TEST(ReportHtml, ReportErrorAndSaveFailure) {
  Report bad;
  bad.error = "bad report";
  HtmlOptions options;
  auto html = htmlToHtml(bad, options);
  EXPECT_NE(html.error.find("bad report"), std::string::npos);
  EXPECT_TRUE(html.html.empty());

  auto root = std::filesystem::temp_directory_path() / "kagami_html_save_failure";
  std::filesystem::remove_all(root);
  writeFile(root / "blocker", "not a directory");
  Report empty;
  std::string error;
  EXPECT_FALSE(saveHtml((root / "blocker" / "report.html").string(), empty, options, error));
  EXPECT_NE(error.find("cannot create"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(ReportHtml, HtmlEscaping) {
  auto defect = makeHtmlDefect("df-<&>", "KGM-<&>");
  defect.checker.name = "N<}&";
  defect.location.file = "src/<&>.c";
  defect.function = "fn_<&>";
  defect.notes = {"note <&>"};
  defect.events.clear();
  std::vector<AnalysisResult> input = {makeResult("src/<&>.c", "fn_<&>", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;

  HtmlOptions options;
  options.title = "T <&>\"'";
  auto html = htmlToHtml(report, options);
  ASSERT_TRUE(html.error.empty()) << html.error;
  EXPECT_NE(html.html.find("T &lt;&amp;&gt;&quot;&#39;"), std::string::npos);
  EXPECT_EQ(html.html.find("src/<&>.c"), std::string::npos);
  EXPECT_NE(html.html.find("src/&lt;&amp;&gt;.c"), std::string::npos);
  EXPECT_NE(html.html.find("fn_&lt;&amp;&gt;"), std::string::npos);
  EXPECT_NE(html.html.find("note &lt;&amp;&gt;"), std::string::npos);
}

TEST(ReportHtml, SaveHtmlRoundTrip) {
  auto defect = makeHtmlDefect("df-save", "KGM-SAVE");
  defect.events.clear();
  defect.notes.clear();
  std::vector<AnalysisResult> input = {makeResult("save.c", "fn", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;

  HtmlOptions options;
  options.title = "KAGAMI Test";
  auto expected = htmlToHtml(report, options);
  ASSERT_TRUE(expected.error.empty()) << expected.error;
  EXPECT_EQ(expected.results, 1u);
  EXPECT_EQ(expected.defects, 1u);

  auto root = std::filesystem::temp_directory_path() / "kagami_html_save";
  std::filesystem::remove_all(root);
  const std::string path = (root / "nested" / "report.html").string();
  std::string error;
  ASSERT_TRUE(saveHtml(path, report, options, error)) << error;
  const std::string saved = readFile(root / "nested" / "report.html");
  EXPECT_EQ(saved, expected.html);
  EXPECT_NE(saved.find("df-save"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(ReportHtml, EventOrderPreserved) {
  auto defect = makeHtmlDefect("df-events", "KGM-EVENT");
  DefectEvent later;
  later.seq = 2;
  later.kind = "deref";
  later.symbol = "p";
  later.loc.file = "src/a.c";
  later.loc.line = 11;
  DefectEvent earlier;
  earlier.seq = 1;
  earlier.kind = "assign";
  earlier.symbol = "p";
  earlier.value = "NULL";
  earlier.loc.file = "src/a.c";
  earlier.loc.line = 10;
  defect.events = {later, earlier}; // HTML preserves the model's vector order

  std::vector<AnalysisResult> input = {makeResult("src/a.c", "fn", {defect})};
  ReportOptions reportOptions;
  auto report = makeReport(input, reportOptions);
  ASSERT_TRUE(report.error.empty()) << report.error;
  auto html = htmlToHtml(report);
  ASSERT_TRUE(html.error.empty()) << html.error;

  const auto secondEvent = html.html.find("seq&quot;: 2");
  const auto firstEvent = html.html.find("seq&quot;: 1");
  ASSERT_NE(secondEvent, std::string::npos);
  ASSERT_NE(firstEvent, std::string::npos);
  EXPECT_LT(secondEvent, firstEvent);
}
