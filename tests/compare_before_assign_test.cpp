// tests/compare_before_assign_test.cpp — KGM-NUL-005
// COMPARE_BEFORE_ASSIGN (T-35).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003
// T-35. Fixture kgm_029.c: cmpBad / Good / NotEqBad / BangBad /
// AfterAssignClean / CondBranchBad.

#include "analysis/budget.h"
#include "checkers/compare_before_assign.h"
#include "checkers/uninit_ptr.h"
#include "checkers/uninit_scalar.h"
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
  CompareBeforeAssignChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_029.c");
}

} // namespace

TEST(CompareBeforeAssign, Meta) {
  CompareBeforeAssignChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-005");
  EXPECT_EQ(c.meta().name, "COMPARE_BEFORE_ASSIGN");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(CompareBeforeAssign, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "cmpBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-005");
  EXPECT_EQ(d.checker.name, "COMPARE_BEFORE_ASSIGN");
  EXPECT_EQ(d.function, "cmpBad");
  EXPECT_EQ(d.location.line, 5); // if (p == 0)
  EXPECT_EQ(d.taxonomy.cwe[0], 457);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p"), std::string::npos);
  // decl + uninit events; decl BEFORE uninit.
  int declSeq = -1, uninitSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "decl" && e.symbol == "p")
      declSeq = e.seq;
    if (e.kind == "uninit" && e.symbol == "p")
      uninitSeq = e.seq;
  }
  EXPECT_GE(declSeq, 0);
  EXPECT_GT(uninitSeq, declSeq);
}

TEST(CompareBeforeAssign, GoodClean) {
  // p = &n initialized first → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "cmpGood").empty());
}

TEST(CompareBeforeAssign, NotEqBadDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "cmpNotEqBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "cmpNotEqBad");
  EXPECT_EQ(defects[0].location.line, 20);
}

TEST(CompareBeforeAssign, BangBadDetects) {
  // !p shape on an uninitialized pointer.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "cmpBangBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "cmpBangBad");
  EXPECT_EQ(defects[0].location.line, 28);
}

TEST(CompareBeforeAssign, AfterAssignClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "cmpAfterAssignClean").empty());
}

TEST(CompareBeforeAssign, CondBranchBadDetects) {
  // if (n) p = &n; (no else) → AND merge → maybe uninit at line 46.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "cmpCondBranchBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "cmpCondBranchBad");
  EXPECT_EQ(defects[0].location.line, 46);
}

TEST(CompareBeforeAssign, UninitScalarOverlap) {
  // The condition also reads the uninitialized pointer: UNINIT_PTR reports
  // it, and UNINIT_SCALAR leaves pointers to it (R11: one report per read).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "cmpBad");
  ASSERT_TRUE(fn);

  CompareBeforeAssignChecker cba;
  UninitScalarChecker sc;
  UninitPtrChecker pc;
  AnalysisBudget b1, b2, b3;
  auto cbaDefects = cba.analyzeFunction(*fn, b1);
  auto scDefects = sc.analyzeFunction(*fn, b2);
  ASSERT_EQ(cbaDefects.size(), 1u);
  EXPECT_EQ(cbaDefects[0].checker.id, "KGM-NUL-005");
  EXPECT_EQ(cbaDefects[0].location.line, 5);
  EXPECT_TRUE(scDefects.empty());
  auto pcDefects = pc.analyzeFunction(*fn, b3);
  ASSERT_EQ(pcDefects.size(), 1u);
  EXPECT_EQ(pcDefects[0].checker.id, "KGM-UNINIT-002");
  EXPECT_EQ(pcDefects[0].location.line, 5);
}

TEST(CompareBeforeAssign, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "cmpBad");
  auto r2 = runChecker(res.tu, "cmpBad");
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
    EXPECT_EQ(r1[0].events[i].loc.line, r2[0].events[i].loc.line);
  }
}