// tests/truncated_conversion_test.cpp — KGM-INT-003
// TRUNCATED_CONVERSION (T-39).
//
// Spec trace: docs/spec/03-checkers.md (int category); impl 0003
// T-39. Fixture kgm_033.c: truncCharBad / Good / truncShortBad /
// truncUCharBad / Good / truncUntrackedClean.

#include "analysis/budget.h"
#include "checkers/truncated_conversion.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::checkers;

namespace {

ir::Node* findFn(ir::TranslationUnit& tu, const std::string& name) {
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == name)
      return fn;
  }
  return nullptr;
}

std::vector<Defect> runChecker(ir::TranslationUnit& tu, const std::string& fnName) {
  ir::Node* fn = findFn(tu, fnName);
  EXPECT_TRUE(fn) << fnName;
  TruncatedConversionChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_033.c");
}

} // namespace

TEST(TruncatedConversion, Meta) {
  TruncatedConversionChecker c;
  EXPECT_EQ(c.meta().id, "KGM-INT-003");
  EXPECT_EQ(c.meta().name, "TRUNCATED_CONVERSION");
  EXPECT_EQ(c.meta().category, "int");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Symbolic);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(TruncatedConversion, CharBadDetects) {
  // x = 300 → [300, 300]; (char)x target [-128, 127] → truncated.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "truncCharBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-INT-003");
  EXPECT_EQ(d.checker.name, "TRUNCATED_CONVERSION");
  EXPECT_EQ(d.function, "truncCharBad");
  EXPECT_EQ(d.location.line, 5); // the cast
  EXPECT_EQ(d.taxonomy.cwe[0], 197);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("char"), std::string::npos);
  EXPECT_NE(d.notes[0].find("300"), std::string::npos);
  EXPECT_NE(d.notes[0].find("[-128, 127]"), std::string::npos);
  // trunc event present.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "trunc")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(TruncatedConversion, CharGoodClean) {
  // x = 100 fits in char.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "truncCharGood").empty());
}

TEST(TruncatedConversion, ShortBadDetects) {
  // 40000 > 32767.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "truncShortBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "truncShortBad");
  EXPECT_EQ(defects[0].location.line, 17);
}

TEST(TruncatedConversion, UCharBadDetects) {
  // -1 < 0 (unsigned target lower bound).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "truncUCharBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "truncUCharBad");
  EXPECT_EQ(defects[0].location.line, 23);
  EXPECT_NE(defects[0].notes[0].find("[0, 255]"), std::string::npos);
}

TEST(TruncatedConversion, UCharGoodClean) {
  // 200 fits in [0, 255].
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "truncUCharGood").empty());
}

TEST(TruncatedConversion, UntrackedClean) {
  // (char)n with untracked parameter range → silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "truncUntrackedClean").empty());
}

TEST(TruncatedConversion, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "truncCharBad");
  auto r2 = runChecker(res.tu, "truncCharBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  EXPECT_EQ(r1[0].integrity, r2[0].integrity);
  EXPECT_EQ(r1[0].impact, r2[0].impact);
  EXPECT_EQ(r1[0].notes, r2[0].notes);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
    EXPECT_EQ(r1[0].events[i].symbol, r2[0].events[i].symbol);
    EXPECT_EQ(r1[0].events[i].value, r2[0].events[i].value);
    EXPECT_EQ(r1[0].events[i].loc.line, r2[0].events[i].loc.line);
  }
}