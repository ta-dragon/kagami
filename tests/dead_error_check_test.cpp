// tests/dead_error_check_test.cpp — KGM-LOG-002 DEAD_ERROR_CHECK
// (T-34).
//
// Spec trace: docs/spec/03-checkers.md (log category); impl 0003
// T-34. Fixture kgm_028.c: decNullFalse / decNullTrue / decIntFalse
// / decIntTrue / decNonNullVacuous / decUntrackedClean.

#include "analysis/budget.h"
#include "checkers/dead_error_check.h"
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
  DeadErrorCheckChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_028.c");
}

} // namespace

TEST(DeadErrorCheck, Meta) {
  DeadErrorCheckChecker c;
  EXPECT_EQ(c.meta().id, "KGM-LOG-002");
  EXPECT_EQ(c.meta().name, "DEAD_ERROR_CHECK");
  EXPECT_EQ(c.meta().category, "log");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Low);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(DeadErrorCheck, NullFalseDetects) {
  // p = malloc(4) → NonNull; `p == 0` always false → dead error
  // branch (CWE-571).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "decNullFalse");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-LOG-002");
  EXPECT_EQ(d.checker.name, "DEAD_ERROR_CHECK");
  EXPECT_EQ(d.function, "decNullFalse");
  EXPECT_EQ(d.location.line, 7); // if (p == 0)
  EXPECT_EQ(d.taxonomy.cwe[0], 571);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Low);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p"), std::string::npos);
  EXPECT_NE(d.notes[0].find("always false"), std::string::npos);
  EXPECT_NE(d.notes[0].find("non-null"), std::string::npos);
  // deadcheck event with direction.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "deadcheck" && e.symbol == "p" && e.value == "always false")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(DeadErrorCheck, NullTrueDetects) {
  // p = 0 → Null; `p == 0` always true → vacuous check (CWE-570).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "decNullTrue");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "decNullTrue");
  EXPECT_EQ(defects[0].location.line, 14);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 570);
  EXPECT_NE(defects[0].notes[0].find("always true"), std::string::npos);
  EXPECT_NE(defects[0].notes[0].find("null"), std::string::npos);
}

TEST(DeadErrorCheck, IntFalseDetects) {
  // x = 3 → [3, 3]; `x < 0` always false.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "decIntFalse");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "decIntFalse");
  EXPECT_EQ(defects[0].location.line, 21);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 571);
  EXPECT_NE(defects[0].notes[0].find("x"), std::string::npos);
  EXPECT_NE(defects[0].notes[0].find("[3, 3]"), std::string::npos);
}

TEST(DeadErrorCheck, IntTrueDetects) {
  // x = 3; `x >= 0` always true.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "decIntTrue");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "decIntTrue");
  EXPECT_EQ(defects[0].location.line, 28);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 570);
}

TEST(DeadErrorCheck, NonNullVacuousDetects) {
  // p = malloc(4); `p != 0` always true → vacuous (CWE-570).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "decNonNullVacuous");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "decNonNullVacuous");
  EXPECT_EQ(defects[0].location.line, 35);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 570);
}

TEST(DeadErrorCheck, UntrackedClean) {
  // rc = produce(n) → untracked range; `rc < 0` undetermined →
  // silent (v0 limitation pinned).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "decUntrackedClean").empty());
}

TEST(DeadErrorCheck, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "decNullFalse");
  auto r2 = runChecker(res.tu, "decNullFalse");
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