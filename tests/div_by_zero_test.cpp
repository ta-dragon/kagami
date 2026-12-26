// tests/div_by_zero_test.cpp  EKGM-INT-002 DIV_BY_ZERO (T-21).
//
// Spec trace: docs/spec/03-checkers.md (int category); impl 0003 T-21.
// Fixture kgm_015.c: const-zero / good-const / unguarded / guarded /
// modulus pairs.

#include "analysis/budget.h"
#include "checkers/div_by_zero.h"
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
  DivByZeroChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

} // namespace

TEST(DivByZero, Meta) {
  DivByZeroChecker c;
  EXPECT_EQ(c.meta().id, "KGM-INT-002");
  EXPECT_EQ(c.meta().name, "DIV_BY_ZERO");
  EXPECT_EQ(c.meta().category, "int");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(DivByZero, ConstZeroDetected) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "divBadConst");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-INT-002");
  EXPECT_EQ(d.checker.name, "DIV_BY_ZERO");
  EXPECT_EQ(d.function, "divBadConst");
  EXPECT_EQ(d.location.line, 6);
  EXPECT_EQ(d.taxonomy.cwe[0], 369);
  EXPECT_EQ(d.integrity, 3); // demonstrable from constants
  // divzero event present.
  bool sawDivZero = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "divzero")
      sawDivZero = true;
  }
  EXPECT_TRUE(sawDivZero);
}

TEST(DivByZero, GoodConstClean) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "divGoodConst").empty());
}

TEST(DivByZero, UnguardedParamDetected) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "divBadVar");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "divBadVar");
  EXPECT_EQ(defects[0].location.line, 19);
  EXPECT_EQ(defects[0].integrity, 2); // possible, no guard
}

TEST(DivByZero, GuardedParamClean) {
  // if (n != 0) r = a / n ↁEguarded.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "divGoodVar").empty());
}

TEST(DivByZero, ModulusDetected) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "modBadConst");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "modBadConst");
  EXPECT_EQ(defects[0].location.line, 34);
  EXPECT_EQ(defects[0].integrity, 3);
}

TEST(DivByZero, Determinism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_015.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "divBadVar");
  auto r2 = runChecker(res.tu, "divBadVar");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  EXPECT_EQ(r1[0].integrity, r2[0].integrity);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
  }
}