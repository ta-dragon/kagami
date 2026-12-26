// tests/uninit_scalar_test.cpp  EKGM-UNINIT-001 UNINIT_SCALAR (T-29).
//
// Spec trace: docs/spec/03-checkers.md (uninit category); impl 0003
// T-29. Fixture kgm_023.c: bad / good / assign-good / cond-bad /
// cond-good / arg-bad / compound-bad / param-clean.

#include "analysis/budget.h"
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
  UninitScalarChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_023.c");
}

} // namespace

TEST(UninitScalar, Meta) {
  UninitScalarChecker c;
  EXPECT_EQ(c.meta().id, "KGM-UNINIT-001");
  EXPECT_EQ(c.meta().name, "UNINIT_SCALAR");
  EXPECT_EQ(c.meta().category, "uninit");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(UninitScalar, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uninitBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-UNINIT-001");
  EXPECT_EQ(d.checker.name, "UNINIT_SCALAR");
  EXPECT_EQ(d.function, "uninitBad");
  EXPECT_EQ(d.location.line, 5); // return x
  EXPECT_EQ(d.taxonomy.cwe[0], 457);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("x"), std::string::npos);
  // decl + uninit events; decl BEFORE uninit.
  int declSeq = -1, uninitSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "decl" && e.symbol == "x")
      declSeq = e.seq;
    if (e.kind == "uninit" && e.symbol == "x")
      uninitSeq = e.seq;
  }
  EXPECT_GE(declSeq, 0);
  EXPECT_GT(uninitSeq, declSeq);
}

TEST(UninitScalar, InitializedClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uninitGood").empty());
}

TEST(UninitScalar, AssignBeforeReadClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uninitAssignGood").empty());
}

TEST(UninitScalar, CondNoElseDetects) {
  // if (flag) x = 1;  (no else) ↁEmerge AND ↁEmaybe uninit.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uninitCondBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "uninitCondBad");
  EXPECT_EQ(defects[0].location.line, 23); // return x
}

TEST(UninitScalar, CondBothBranchesClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uninitCondGood").empty());
}

TEST(UninitScalar, ArgReadDetects) {
  // helper(x): argument read of uninitialized x.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uninitArgBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "uninitArgBad");
  EXPECT_EQ(defects[0].location.line, 41);
}

TEST(UninitScalar, CompoundAssignReadsDetects) {
  // x += 1 reads x (first read per symbol reported).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uninitCompoundBad");
  ASSERT_EQ(defects.size(), 1u); // dedup: the later `return x` is silent
  EXPECT_EQ(defects[0].function, "uninitCompoundBad");
  EXPECT_EQ(defects[0].location.line, 46); // x += 1
}

TEST(UninitScalar, ParamClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uninitParamClean").empty());
}

TEST(UninitScalar, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "uninitBad");
  auto r2 = runChecker(res.tu, "uninitBad");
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