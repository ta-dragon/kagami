// tests/shift_problem_test.cpp — KGM-INT-005 SHIFT_PROBLEM (T-40).
//
// Spec trace: docs/spec/03-checkers.md (int category); impl 0003
// T-40. Fixture kgm_034.c: shiftBigBad / BigGood / shiftNegBad /
// shiftAssignBad / shiftRangeCopyBad / shiftUntrackedClean.

#include "analysis/budget.h"
#include "checkers/shift_problem.h"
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
  ShiftProblemChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_034.c");
}

} // namespace

TEST(ShiftProblem, Meta) {
  ShiftProblemChecker c;
  EXPECT_EQ(c.meta().id, "KGM-INT-005");
  EXPECT_EQ(c.meta().name, "SHIFT_PROBLEM");
  EXPECT_EQ(c.meta().category, "int");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Symbolic);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(ShiftProblem, BigBadDetects) {
  // x << 64 with int (width 32) → amount reaches/exceeds width.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "shiftBigBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-INT-005");
  EXPECT_EQ(d.checker.name, "SHIFT_PROBLEM");
  EXPECT_EQ(d.function, "shiftBigBad");
  EXPECT_EQ(d.location.line, 5); // return x << 64;
  EXPECT_EQ(d.taxonomy.cwe[0], 758);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("64"), std::string::npos);
  EXPECT_NE(d.notes[0].find("32"), std::string::npos);
  EXPECT_NE(d.notes[0].find("exceeds"), std::string::npos);
  // shift event with direction.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "shift" && e.value == "big")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(ShiftProblem, BigGoodClean) {
  // x << 3: 3 < 32 → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "shiftBigGood").empty());
}

TEST(ShiftProblem, NegBadDetects) {
  // x << n with n = -1 → negative shift.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "shiftNegBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "shiftNegBad");
  EXPECT_EQ(defects[0].location.line, 16);
  EXPECT_NE(defects[0].notes[0].find("negative"), std::string::npos);
  bool sawEvent = false;
  for (const DefectEvent& e : defects[0].events) {
    if (e.kind == "shift" && e.value == "negative")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(ShiftProblem, AssignBadDetects) {
  // x <<= 40 → compound shift site.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "shiftAssignBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "shiftAssignBad");
  EXPECT_EQ(defects[0].location.line, 21);
}

TEST(ShiftProblem, RangeCopyBadDetects) {
  // a = b ([40, 40]); x << a → propagation through the copy.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "shiftRangeCopyBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "shiftRangeCopyBad");
  EXPECT_EQ(defects[0].location.line, 30);
}

TEST(ShiftProblem, UntrackedClean) {
  // x << n with untracked parameter → silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "shiftUntrackedClean").empty());
}

TEST(ShiftProblem, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "shiftBigBad");
  auto r2 = runChecker(res.tu, "shiftBigBad");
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