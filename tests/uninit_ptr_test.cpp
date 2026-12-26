// tests/uninit_ptr_test.cpp — KGM-UNINIT-002 UNINIT_PTR (T-30).
//
// Spec trace: docs/spec/03-checkers.md (uninit category); impl 0003
// T-30. Fixture kgm_024.c: upBad / Good / AssignGood / MemberBad /
// CondBad / CondGood / FreeBad / ScalarPartition.

#include "analysis/budget.h"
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
  UninitPtrChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_024.c");
}

} // namespace

TEST(UninitPtr, Meta) {
  UninitPtrChecker c;
  EXPECT_EQ(c.meta().id, "KGM-UNINIT-002");
  EXPECT_EQ(c.meta().name, "UNINIT_PTR");
  EXPECT_EQ(c.meta().category, "uninit");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(UninitPtr, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "upBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-UNINIT-002");
  EXPECT_EQ(d.checker.name, "UNINIT_PTR");
  EXPECT_EQ(d.function, "upBad");
  EXPECT_EQ(d.location.line, 9); // int y = *p;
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

TEST(UninitPtr, InitializedClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "upGood").empty());
}

TEST(UninitPtr, AssignBeforeUseClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "upAssignGood").empty());
}

TEST(UninitPtr, MemberUseDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "upMemberBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "upMemberBad");
  EXPECT_EQ(defects[0].location.line, 30); // p->v
}

TEST(UninitPtr, CondNoElseDetects) {
  // if (flag) p = &x; (no else) → AND merge → maybe uninit.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "upCondBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "upCondBad");
  EXPECT_EQ(defects[0].location.line, 38); // int y = *p;
}

TEST(UninitPtr, CondBothBranchesClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "upCondGood").empty());
}

TEST(UninitPtr, FreeUninitDetects) {
  // free(p) is a pointer use: p uninitialized → defect.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "upFreeBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "upFreeBad");
  EXPECT_EQ(defects[0].location.line, 55); // free(p)
}

TEST(UninitPtr, ScalarReadPartition) {
  // upScalarPartition: plain scalar read → T-29 (UNINIT_SCALAR)
  // fires; T-30 (pointer uses only) stays silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "upScalarPartition");
  ASSERT_TRUE(fn);

  UninitScalarChecker sc;
  UninitPtrChecker pc;
  AnalysisBudget b1, b2;
  auto scDefects = sc.analyzeFunction(*fn, b1);
  auto pcDefects = pc.analyzeFunction(*fn, b2);
  ASSERT_EQ(scDefects.size(), 1u);
  EXPECT_EQ(scDefects[0].checker.id, "KGM-UNINIT-001");
  EXPECT_TRUE(pcDefects.empty());
}

TEST(UninitPtr, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "upBad");
  auto r2 = runChecker(res.tu, "upBad");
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