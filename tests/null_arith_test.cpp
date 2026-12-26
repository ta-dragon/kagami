// tests/null_arith_test.cpp — KGM-NUL-004 NULL_ARITH (T-25).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003 T-25.
// Fixture kgm_019.c: arithBad / Good / Checked / IncBad / subBad /
// bothBad (T-22 partition).

#include "analysis/budget.h"
#include "checkers/null_arith.h"
#include "checkers/null_forward.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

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
  NullArithChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_019.c");
}

} // namespace

TEST(NullArith, Meta) {
  NullArithChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-004");
  EXPECT_EQ(c.meta().name, "NULL_ARITH");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(NullArith, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "arithBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-004");
  EXPECT_EQ(d.checker.name, "NULL_ARITH");
  EXPECT_EQ(d.function, "arithBad");
  EXPECT_EQ(d.location.line, 6); // p + n
  EXPECT_EQ(d.taxonomy.cwe[0], 476);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::High);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p"), std::string::npos);
  // nullarith event for p present.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "nullarith" && e.symbol == "p")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(NullArith, GoodNonNullClean) {
  // p = malloc(4) → NonNull → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "arithGood").empty());
}

TEST(NullArith, CheckedBranchClean) {
  // if (p != 0) guards the arithmetic.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "arithChecked").empty());
}

TEST(NullArith, IncOnNullDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "arithIncBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "arithIncBad");
  EXPECT_EQ(defects[0].location.line, 23); // p++
  EXPECT_EQ(defects[0].integrity, 3);
}

TEST(NullArith, SubOnNullDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "subBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "subBad");
  EXPECT_EQ(defects[0].location.line, 29); // p - n
}

TEST(NullArith, CrossCheckerPartition) {
  // bothBad: deref (line 34) → KGM-NUL-001, arithmetic (line 35) →
  // KGM-NUL-004. One defect per checker at different locations.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "bothBad");
  ASSERT_TRUE(fn);

  NullForwardChecker nf;
  NullArithChecker na;
  AnalysisBudget b1, b2;
  auto nfDefects = nf.analyzeFunction(*fn, b1);
  auto naDefects = na.analyzeFunction(*fn, b2);

  ASSERT_EQ(nfDefects.size(), 1u);
  EXPECT_EQ(nfDefects[0].checker.id, "KGM-NUL-001");
  EXPECT_EQ(nfDefects[0].location.line, 34); // int q = *p;

  ASSERT_EQ(naDefects.size(), 1u);
  EXPECT_EQ(naDefects[0].checker.id, "KGM-NUL-004");
  EXPECT_EQ(naDefects[0].location.line, 35); // int *r = p + n;

  EXPECT_NE(nfDefects[0].location.line, naDefects[0].location.line);
}

TEST(NullArith, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "arithBad");
  auto r2 = runChecker(res.tu, "arithBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  EXPECT_EQ(r1[0].integrity, r2[0].integrity);
  EXPECT_EQ(r1[0].impact, r2[0].impact);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
    EXPECT_EQ(r1[0].events[i].symbol, r2[0].events[i].symbol);
    EXPECT_EQ(r1[0].events[i].loc.line, r2[0].events[i].loc.line);
  }
}