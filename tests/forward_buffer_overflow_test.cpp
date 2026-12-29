// tests/forward_buffer_overflow_test.cpp — KGM-BUF-001
// FORWARD_BUFFER_OVERFLOW (T-31).
//
// Spec trace: docs/spec/03-checkers.md (buf category); impl 0003
// T-31. Fixture kgm_025.c: fwdBad / Good / AssignBad / AssignGood /
// BoundVarBad / GlobalBad / PostLoop.

#include "analysis/budget.h"
#include "checkers/forward_buffer_overflow.h"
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
  ForwardBufferOverflowChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_025.c");
}

} // namespace

TEST(ForwardBufferOverflow, Meta) {
  ForwardBufferOverflowChecker c;
  EXPECT_EQ(c.meta().id, "KGM-BUF-001");
  EXPECT_EQ(c.meta().name, "FORWARD_BUFFER_OVERFLOW");
  EXPECT_EQ(c.meta().category, "buf");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Symbolic);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(ForwardBufferOverflow, BadPairDetects) {
  // i <= 8 with buf[8]: in-loop index reaches 8 → one past.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "fwdBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-BUF-001");
  EXPECT_EQ(d.checker.name, "FORWARD_BUFFER_OVERFLOW");
  EXPECT_EQ(d.function, "fwdBad");
  EXPECT_EQ(d.location.line, 7); // buf[i] = i;
  EXPECT_EQ(d.taxonomy.cwe[0], 787);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::High);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("buf"), std::string::npos);
  EXPECT_NE(d.notes[0].find("8"), std::string::npos);
  // assign (i = 0) + loop condition + overflow events, in that order.
  int assignSeq = -1, boundSeq = -1, overflowSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "assign" && e.symbol == "i")
      assignSeq = e.seq;
    if (e.kind == "branch" && e.symbol == "i")
      boundSeq = e.seq; // the loop condition the path took
    if (e.kind == "overflow")
      overflowSeq = e.seq;
  }
  EXPECT_GE(assignSeq, 0);
  EXPECT_GE(boundSeq, assignSeq);
  EXPECT_GT(overflowSeq, boundSeq);
}

TEST(ForwardBufferOverflow, GoodLessClean) {
  // i < 8: in-loop max 7 → clean (the task's good pair).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "fwdGood").empty());
}

TEST(ForwardBufferOverflow, AssignBadDetects) {
  // Straight-line: i = 4, buf[4] length 4 → one past.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "fwdAssignBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "fwdAssignBad");
  EXPECT_EQ(defects[0].location.line, 24);
}

TEST(ForwardBufferOverflow, AssignGoodClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "fwdAssignGood").empty());
}

TEST(ForwardBufferOverflow, TrackedBoundVarDetects) {
  // int lim = 8; i <= lim → bound resolved through the range map.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "fwdBoundVarBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "fwdBoundVarBad");
  EXPECT_EQ(defects[0].location.line, 40); // buf[i] = i;
  // The path shows the loop condition with the tracked bound.
  bool sawBound = false;
  for (const DefectEvent& e : defects[0].events) {
    if (e.kind == "branch" && e.condition == "i <= lim")
      sawBound = true;
  }
  EXPECT_TRUE(sawBound);
}

TEST(ForwardBufferOverflow, GlobalBaseDetects) {
  // int gbuf[4]; gbuf[9]: a global array has its declared size (R14).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto defects = runChecker(res.tu, "fwdGlobalBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].location.line, 49);
}

TEST(ForwardBufferOverflow, PostLoopExitDetects) {
  // i < 8 loop (in-loop clean) but exit i = 8: the post-loop
  // subscript is one past → defect at the return.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "fwdPostLoop");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "fwdPostLoop");
  EXPECT_EQ(defects[0].location.line, 58); // return buf[i];
  EXPECT_EQ(defects[0].integrity, 3);
}

TEST(ForwardBufferOverflow, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "fwdBad");
  auto r2 = runChecker(res.tu, "fwdBad");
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