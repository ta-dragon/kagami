// tests/analysis_test.cpp — AnalysisResult/Defect model (T-01).
//
// Spec trace: docs/spec/04-interfaces.md §4 (Defect data model),
// docs/impl/0003 T-01. Assertions: construction, field access, JSON shape
// (keys/values/order/escaping), determinism, error paths.

#include "analysis/defect.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami::analysis;

namespace {

// The canonical example from spec 04 §4.
Defect makeSpecExample() {
  Defect d;
  d.id = "df-018f3c";
  d.fingerprint = "9f2ac4e7";
  d.checker = {"KGM-NUL-001", "FORWARD_NULL"};
  d.taxonomy.cwe = {476};
  d.integrity = 4;
  d.impact = Impact::High;
  d.state = DefectState::New;
  d.location = {"src/core/parser.c", 142, 9};
  d.function = "parse_header";
  d.events = {
      {1, "assign", "p", "NULL", "", false, false, {"parser.c", 130, 5}},
      {2, "branch", "p", "", "p != NULL", true, false, {"parser.c", 138, 3}},
      {3, "branch", "p", "", "p != NULL", true, true, {"parser.c", 140, 3}},
      {4, "deref", "p", "", "", false, false, {"parser.c", 142, 9}},
  };
  d.notes = {"分岐検査は else 側でのみ失敗する経路"};
  return d;
}

} // namespace

TEST(AnalysisModel, FieldsRoundTrip) {
  Defect d = makeSpecExample();
  EXPECT_EQ(d.id, "df-018f3c");
  EXPECT_EQ(d.fingerprint, "9f2ac4e7");
  EXPECT_EQ(d.checker.id, "KGM-NUL-001");
  EXPECT_EQ(d.checker.name, "FORWARD_NULL");
  EXPECT_EQ(d.taxonomy.cwe, std::vector<int>{476});
  EXPECT_EQ(d.integrity, 4);
  EXPECT_EQ(impactToString(d.impact), "High");
  EXPECT_EQ(stateToString(d.state), "new");
  EXPECT_EQ(d.location.file, "src/core/parser.c");
  EXPECT_EQ(d.location.line, 142);
  EXPECT_EQ(d.location.column, 9);
  EXPECT_EQ(d.function, "parse_header");
  ASSERT_EQ(d.events.size(), 4u);
  EXPECT_EQ(d.events[0].kind, "assign");
  EXPECT_TRUE(d.events[1].hasTaken);
  EXPECT_FALSE(d.events[1].taken);
  EXPECT_TRUE(d.events[2].hasTaken);
  EXPECT_TRUE(d.events[2].taken);
  EXPECT_EQ(d.events[2].condition, "p != NULL");
  EXPECT_EQ(d.notes, std::vector<std::string>{"分岐検査は else 側でのみ失敗する経路"});
}

TEST(AnalysisModel, DefaultsAreSane) {
  Defect d;
  EXPECT_EQ(d.integrity, 1);
  EXPECT_EQ(stateToString(d.state), "new");
  EXPECT_EQ(impactToString(d.impact), "Medium");
  EXPECT_EQ(d.occurrenceCount, 1);
  EXPECT_TRUE(d.events.empty());
}

TEST(AnalysisModel, JsonShape) {
  const std::string j = defectToJson(makeSpecExample());
  // Key order is fixed (spec 04 §4 document order → determinism).
  const auto idPos = j.find("\"id\"");
  const auto fpPos = j.find("\"fingerprint\"");
  const auto ckPos = j.find("\"checker\"");
  const auto taxPos = j.find("\"taxonomy\"");
  const auto intPos = j.find("\"integrity\"");
  const auto impPos = j.find("\"impact\"");
  const auto stPos = j.find("\"state\"");
  const auto locPos = j.find("\"location\"");
  const auto fnPos = j.find("\"function\"");
  const auto evPos = j.find("\"events\"");
  const auto ntPos = j.find("\"notes\"");
  ASSERT_NE(idPos, std::string::npos);
  EXPECT_LT(idPos, fpPos);
  EXPECT_LT(fpPos, ckPos);
  EXPECT_LT(ckPos, taxPos);
  EXPECT_LT(taxPos, intPos);
  EXPECT_LT(intPos, impPos);
  EXPECT_LT(impPos, stPos);
  EXPECT_LT(stPos, locPos);
  EXPECT_LT(locPos, fnPos);
  EXPECT_LT(fnPos, evPos);
  EXPECT_LT(evPos, ntPos);

  EXPECT_NE(j.find("\"KGM-NUL-001\""), std::string::npos);
  EXPECT_NE(j.find("\"FORWARD_NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"cwe\": [476]"), std::string::npos);
  EXPECT_NE(j.find("\"integrity\": 4"), std::string::npos);
  EXPECT_NE(j.find("\"impact\": \"High\""), std::string::npos);
  EXPECT_NE(j.find("\"state\": \"new\""), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"src/core/parser.c\""), std::string::npos);
  EXPECT_NE(j.find("\"line\": 142"), std::string::npos);
  EXPECT_NE(j.find("\"function\": \"parse_header\""), std::string::npos);
  // Events: assign carries value, branch carries condition+taken.
  EXPECT_NE(j.find("\"seq\": 1"), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"assign\""), std::string::npos);
  EXPECT_NE(j.find("\"value\": \"NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"branch\""), std::string::npos);
  EXPECT_NE(j.find("\"condition\": \"p != NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"taken\": false"), std::string::npos);
  EXPECT_NE(j.find("\"taken\": true"), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"deref\""), std::string::npos);
  EXPECT_NE(j.find("分岐検査は else 側でのみ失敗する経路"), std::string::npos);
}

TEST(AnalysisModel, JsonEscaping) {
  Defect d = makeSpecExample();
  d.notes = {R"(note with "quote" and \back and
newline)"};
  d.location.file = "a\"b\\c.c";
  const std::string j = defectToJson(d);
  // Expected JSON-escaped forms (plain escapes: no raw-string ambiguity).
  const std::string wantNote = "\"note with \\\"quote\\\" and \\\\back and\\nnewline\"";
  EXPECT_NE(j.find(wantNote), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"a\\\"b\\\\c.c\""), std::string::npos);
}

TEST(AnalysisModel, Determinism) {
  const Defect d = makeSpecExample();
  EXPECT_EQ(defectToJson(d), defectToJson(d));
  // Event order is preserved verbatim.
  const std::string j = defectToJson(d);
  const auto s1 = j.find("\"seq\": 1");
  const auto s4 = j.find("\"seq\": 4");
  ASSERT_NE(s1, std::string::npos);
  EXPECT_LT(s1, s4);
}

TEST(AnalysisModel, JsonErrorPaths) {
  // Default-constructed defect: no events/notes/cwe → empty arrays, no crash.
  Defect bare;
  bare.id = "df-000000";
  bare.checker = {"KGM-LOG-001", "DEAD_CODE"};
  const std::string j = defectToJson(bare);
  EXPECT_NE(j.find("\"cwe\": []"), std::string::npos);
  EXPECT_NE(j.find("\"standards\": []"), std::string::npos);
  EXPECT_NE(j.find("\"events\": []"), std::string::npos);
  EXPECT_NE(j.find("\"notes\": []"), std::string::npos);

  // Empty checker id still round-trips.
  Defect noCk;
  noCk.id = "df-000001";
  EXPECT_NE(defectToJson(noCk).find("\"checker\""), std::string::npos);
}

TEST(AnalysisModel, AnalysisResultJson) {
  AnalysisResult r;
  r.function = "parse_header";
  r.file = "src/core/parser.c";
  r.defects.push_back(makeSpecExample());
  Defect second = makeSpecExample();
  second.id = "df-02b1a0";
  second.integrity = 2;
  second.impact = Impact::Low;
  r.defects.push_back(second);

  const std::string j = resultToJson(r);
  EXPECT_NE(j.find("\"function\": \"parse_header\""), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"src/core/parser.c\""), std::string::npos);
  const auto d1 = j.find("\"df-018f3c\"");
  const auto d2 = j.find("\"df-02b1a0\"");
  ASSERT_NE(d1, std::string::npos);
  EXPECT_LT(d1, d2); // push order preserved

  // Empty result → valid empty array.
  AnalysisResult empty;
  empty.function = "fact";
  empty.file = "c_basic.c";
  EXPECT_NE(resultToJson(empty).find("\"defects\": []"), std::string::npos);
  EXPECT_EQ(resultToJson(empty), resultToJson(empty)); // determinism
}
