// tests/null_forward_test.cpp — KGM-NUL-001 FORWARD_NULL (T-22).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003 T-22.
// Fixture kgm_016.c: nullBad / nullGood / nullMemberBad / nullGuard.

#include "analysis/budget.h"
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
  NullForwardChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

} // namespace

TEST(NullForward, Meta) {
  NullForwardChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-001");
  EXPECT_EQ(c.meta().name, "FORWARD_NULL");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(NullForward, BadPairDetects) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_016.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "nullBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-001");
  EXPECT_EQ(d.checker.name, "FORWARD_NULL");
  EXPECT_EQ(d.function, "nullBad");
  EXPECT_EQ(d.location.line, 10); // the *p deref
  EXPECT_EQ(d.taxonomy.cwe[0], 476);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::High);
  // deref event present.
  bool sawDeref = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "deref" && e.symbol == "p")
      sawDeref = true;
  }
  EXPECT_TRUE(sawDeref);
}

TEST(NullForward, GoodPairClean) {
  // p checked by `if (p != 0)` before the deref.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_016.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "nullGood").empty());
}

TEST(NullForward, MemberDerefDetects) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_016.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "nullMemberBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "nullMemberBad");
  EXPECT_EQ(defects[0].location.line, 25);
}

TEST(NullForward, MallocSummaryClean) {
  // p = malloc(4) after the guard → NonNull at the deref.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_016.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "nullGuard").empty());
}

TEST(NullForward, Determinism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_016.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "nullBad");
  auto r2 = runChecker(res.tu, "nullBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  EXPECT_EQ(r1[0].integrity, r2[0].integrity);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
    EXPECT_EQ(r1[0].events[i].symbol, r2[0].events[i].symbol);
  }
}