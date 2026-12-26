// tests/off_by_one_test.cpp — KGM-BUF-003 OFF_BY_ONE (T-38).
//
// Spec trace: docs/spec/03-checkers.md (buf category); impl 0003
// T-38. Fixture kgm_032.c: obeLeBad / obeLtGood /
// obeLeMinusOneGood / obeLtMinusOneBad / obeBoundOnlyBad.

#include "analysis/budget.h"
#include "checkers/forward_buffer_overflow.h"
#include "checkers/off_by_one.h"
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
  OffByOneChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_032.c");
}

} // namespace

TEST(OffByOne, Meta) {
  OffByOneChecker c;
  EXPECT_EQ(c.meta().id, "KGM-BUF-003");
  EXPECT_EQ(c.meta().name, "OFF_BY_ONE");
  EXPECT_EQ(c.meta().category, "buf");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Symbolic);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(OffByOne, LeBadDetects) {
  // i <= 8 with buf[8]: max index 8 == length → one too many.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "obeLeBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-BUF-003");
  EXPECT_EQ(d.checker.name, "OFF_BY_ONE");
  EXPECT_EQ(d.function, "obeLeBad");
  EXPECT_EQ(d.location.line, 6); // the loop condition
  EXPECT_EQ(d.taxonomy.cwe[0], 193);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("buf"), std::string::npos);
  EXPECT_NE(d.notes[0].find("too many"), std::string::npos);
  // bound + offbyone events.
  bool sawBound = false, sawObo = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "bound" && e.value == "8")
      sawBound = true;
    if (e.kind == "offbyone" && e.value == "too many")
      sawObo = true;
  }
  EXPECT_TRUE(sawBound);
  EXPECT_TRUE(sawObo);
}

TEST(OffByOne, LtGoodClean) {
  // i < 8: max 7 → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "obeLtGood").empty());
}

TEST(OffByOne, LeMinusOneGoodClean) {
  // i <= len - 1 (len = 8): max 7 → correct.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "obeLeMinusOneGood").empty());
}

TEST(OffByOne, LtMinusOneBadDetects) {
  // i < len - 1 (len = 8): max 6 == L-2 with the minus shape →
  // one too few (misses the last element).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "obeLtMinusOneBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "obeLtMinusOneBad");
  EXPECT_EQ(defects[0].location.line, 35);
  EXPECT_NE(defects[0].notes[0].find("too few"), std::string::npos);
  bool sawObo = false;
  for (const DefectEvent& e : defects[0].events) {
    if (e.kind == "offbyone" && e.value == "too few")
      sawObo = true;
  }
  EXPECT_TRUE(sawObo);
}

TEST(OffByOne, BoundOnlyDetects) {
  // No subscript — the bound pattern alone fires; T-31 (forward)
  // stays silent (partition pinned).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "obeBoundOnlyBad");
  ASSERT_TRUE(fn);

  OffByOneChecker obo;
  ForwardBufferOverflowChecker fwd;
  AnalysisBudget b1, b2;
  auto oboDefects = obo.analyzeFunction(*fn, b1);
  auto fwdDefects = fwd.analyzeFunction(*fn, b2);
  ASSERT_EQ(oboDefects.size(), 1u);
  EXPECT_EQ(oboDefects[0].location.line, 45);
  EXPECT_TRUE(fwdDefects.empty());
}

TEST(OffByOne, OverlapWithForward) {
  // obeLeBad (i <= 8 WITH subscript): T-31 fires at the subscript
  // (line 7), T-38 fires at the bound (line 6) — distinct classes.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "obeLeBad");
  ASSERT_TRUE(fn);

  OffByOneChecker obo;
  ForwardBufferOverflowChecker fwd;
  AnalysisBudget b1, b2;
  auto oboDefects = obo.analyzeFunction(*fn, b1);
  auto fwdDefects = fwd.analyzeFunction(*fn, b2);
  ASSERT_EQ(oboDefects.size(), 1u);
  EXPECT_EQ(oboDefects[0].checker.id, "KGM-BUF-003");
  EXPECT_EQ(oboDefects[0].location.line, 6);
  ASSERT_EQ(fwdDefects.size(), 1u);
  EXPECT_EQ(fwdDefects[0].checker.id, "KGM-BUF-001");
  EXPECT_EQ(fwdDefects[0].location.line, 7);
  EXPECT_NE(oboDefects[0].location.line, fwdDefects[0].location.line);
}

TEST(OffByOne, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "obeLtMinusOneBad");
  auto r2 = runChecker(res.tu, "obeLtMinusOneBad");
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