// tests/backward_buffer_overflow_test.cpp — KGM-BUF-002
// BACKWARD_BUFFER_OVERFLOW (T-32).
//
// Spec trace: docs/spec/03-checkers.md (buf category); impl 0003
// T-32. Fixture kgm_026.c: bwdBad / Good / StraightBad /
// StraightGood / ForwardSilent (T-31 partition) / ExitBad.

#include "analysis/budget.h"
#include "checkers/backward_buffer_overflow.h"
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
  BackwardBufferOverflowChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_026.c");
}

} // namespace

TEST(BackwardBufferOverflow, Meta) {
  BackwardBufferOverflowChecker c;
  EXPECT_EQ(c.meta().id, "KGM-BUF-002");
  EXPECT_EQ(c.meta().name, "BACKWARD_BUFFER_OVERFLOW");
  EXPECT_EQ(c.meta().category, "buf");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Symbolic);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(BackwardBufferOverflow, BadPairDetects) {
  // i >= -1 with buf[8]: in-loop index reaches -1 → before start.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "bwdBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-BUF-002");
  EXPECT_EQ(d.checker.name, "BACKWARD_BUFFER_OVERFLOW");
  EXPECT_EQ(d.function, "bwdBad");
  EXPECT_EQ(d.location.line, 7); // buf[i] = i;
  EXPECT_EQ(d.taxonomy.cwe[0], 787);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::High);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("buf"), std::string::npos);
  EXPECT_NE(d.notes[0].find("-1"), std::string::npos);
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

TEST(BackwardBufferOverflow, GoodCountdownClean) {
  // i >= 0: in-loop [0, 0] → clean (the classic countdown).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "bwdGood").empty());
}

TEST(BackwardBufferOverflow, StraightBadDetects) {
  // int i = -1; buf[i] → lo < 0.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "bwdStraightBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "bwdStraightBad");
  EXPECT_EQ(defects[0].location.line, 24);
}

TEST(BackwardBufferOverflow, StraightGoodClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "bwdStraightGood").empty());
}

TEST(BackwardBufferOverflow, ForwardOnlySilentPartition) {
  // The partition contract pinned in one place:
  //  - bwdForwardSilent (i < 8): backward checker silent (forward
  //    checker silent too — this shape is T-31's good pair);
  //  - fwdBad (kgm_025, i <= 8): T-31 (forward) fires; T-32
  //    (backward) stays silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  frontend::ClangFrontend fe;
  auto res25 = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_025.c");
  ASSERT_TRUE(res25.ok) << res25.error;

  ForwardBufferOverflowChecker fwd;
  BackwardBufferOverflowChecker bwd;
  AnalysisBudget b1, b2, b3, b4;

  ir::Node* silentFn = findFn(res.tu, "bwdForwardSilent");
  ASSERT_TRUE(silentFn);
  auto bwdSilent = bwd.analyzeFunction(*silentFn, b3);
  EXPECT_TRUE(bwdSilent.empty());

  ir::Node* fwdFn = findFn(res25.tu, "fwdBad");
  ASSERT_TRUE(fwdFn);
  auto fwdDefects = fwd.analyzeFunction(*fwdFn, b1);
  auto bwdDefects = bwd.analyzeFunction(*fwdFn, b4);
  ASSERT_EQ(fwdDefects.size(), 1u);
  EXPECT_EQ(fwdDefects[0].checker.id, "KGM-BUF-001");
  EXPECT_EQ(fwdDefects[0].location.line, 7);
  EXPECT_TRUE(bwdDefects.empty());
}

TEST(BackwardBufferOverflow, ExitBadDetects) {
  // i >= 0 countdown: in-loop clean, exit i = -1 → post-loop
  // subscript is before the start.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "bwdExitBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "bwdExitBad");
  EXPECT_EQ(defects[0].location.line, 50); // return buf[i];
  EXPECT_EQ(defects[0].integrity, 3);
}

TEST(BackwardBufferOverflow, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "bwdBad");
  auto r2 = runChecker(res.tu, "bwdBad");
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