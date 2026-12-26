// tests/int_overflow_test.cpp — KGM-INT-001 INTEGER_OVERFLOW (T-20).
//
// Spec trace: docs/spec/03-checkers.md (int category); impl 0003 T-20.
// Fixture kgm_014.c: ovfBad (2^62 * 2) / ovfGood (1000 * 2).

#include "analysis/budget.h"
#include "checkers/int_overflow.h"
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
  IntOverflowChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

} // namespace

TEST(IntOverflow, Meta) {
  IntOverflowChecker c;
  EXPECT_EQ(c.meta().id, "KGM-INT-001");
  EXPECT_EQ(c.meta().name, "INTEGER_OVERFLOW");
  EXPECT_EQ(c.meta().category, "int");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(IntOverflow, BadPairDetects) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_014.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "ovfBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-INT-001");
  EXPECT_EQ(d.checker.name, "INTEGER_OVERFLOW");
  EXPECT_EQ(d.function, "ovfBad");
  // Primary location: the overflowing multiply (b = a * 2).
  EXPECT_EQ(d.location.line, 4);
  EXPECT_FALSE(d.taxonomy.cwe.empty());
  EXPECT_EQ(d.taxonomy.cwe[0], 190);
  // Events: decl a, overflow at the multiply, decl b, return b.
  ASSERT_EQ(d.events.size(), 4u);
  EXPECT_EQ(d.events[0].kind, "assign");
  EXPECT_EQ(d.events[0].symbol, "a");
  EXPECT_EQ(d.events[1].kind, "overflow");
  EXPECT_EQ(d.events[1].symbol, "b");
  EXPECT_EQ(d.events[2].kind, "assign");
  EXPECT_EQ(d.events[2].symbol, "b");
  EXPECT_EQ(d.events[3].kind, "assign");
  EXPECT_EQ(d.events[3].symbol, "return");
  // Seq numbering.
  EXPECT_EQ(d.events[0].seq, 0);
  EXPECT_EQ(d.events[1].seq, 1);
  EXPECT_EQ(d.events[2].seq, 2);
  EXPECT_EQ(d.events[3].seq, 3);
}

TEST(IntOverflow, GoodPairClean) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_014.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "ovfGood");
  EXPECT_TRUE(defects.empty());
}

TEST(IntOverflow, SubAndUnaryOverflow) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_014.c");
  ASSERT_TRUE(res.ok) << res.error;

  // subOvf: 0 - LLONG_MIN.
  auto sub = runChecker(res.tu, "subOvf");
  ASSERT_EQ(sub.size(), 1u);
  EXPECT_EQ(sub[0].function, "subOvf");
  EXPECT_EQ(sub[0].location.line, 16);

  // negOvf: -LLONG_MIN via unary.
  auto neg = runChecker(res.tu, "negOvf");
  ASSERT_EQ(neg.size(), 1u);
  EXPECT_EQ(neg[0].function, "negOvf");
  EXPECT_EQ(neg[0].location.line, 22);
}

TEST(IntOverflow, NoFalsePositiveOnParams) {
  // mulParam(int n): n * n — param range unknown → no report (v0
  // conservative; branch-constraint refinement is later).
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_014.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto defects = runChecker(res.tu, "mulParam");
  EXPECT_TRUE(defects.empty());
}

TEST(IntOverflow, Determinism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_014.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "ovfBad");
  auto r2 = runChecker(res.tu, "ovfBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
    EXPECT_EQ(r1[0].events[i].symbol, r2[0].events[i].symbol);
  }
}