// tests/null_assign_then_check_test.cpp — KGM-NUL-006
// NULL_ASSIGN_THEN_CHECK (T-36).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003
// T-36. Fixture kgm_030.c: catInitBad / catAssignBad /
// catUnrelatedBetween / catCallBetweenClean / catBangBad /
// catMallocBad.

#include "analysis/budget.h"
#include "checkers/dead_error_check.h"
#include "checkers/null_assign_then_check.h"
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
  NullAssignThenCheckChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_030.c");
}

} // namespace

TEST(NullAssignThenCheck, Meta) {
  NullAssignThenCheckChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-006");
  EXPECT_EQ(c.meta().name, "NULL_ASSIGN_THEN_CHECK");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Low);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(NullAssignThenCheck, InitBadDetects) {
  // p = 0 (init) then p == 0 → always true (CWE-570).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "catInitBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-006");
  EXPECT_EQ(d.checker.name, "NULL_ASSIGN_THEN_CHECK");
  EXPECT_EQ(d.function, "catInitBad");
  EXPECT_EQ(d.location.line, 7); // if (p == 0)
  EXPECT_EQ(d.taxonomy.cwe[0], 570);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Low);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p"), std::string::npos);
  EXPECT_NE(d.notes[0].find("null"), std::string::npos);
  EXPECT_NE(d.notes[0].find("always true"), std::string::npos);
  // deadcheck event with direction.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "deadcheck" && e.symbol == "p" && e.value == "always true")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(NullAssignThenCheck, AssignBadDetects) {
  // p = 0 then p != 0 → always false (CWE-571).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "catAssignBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "catAssignBad");
  EXPECT_EQ(defects[0].location.line, 15);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 571);
}

TEST(NullAssignThenCheck, UnrelatedBetweenFires) {
  // n = n + 1 mentions neither p nor the check → pending survives.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "catUnrelatedBetween");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "catUnrelatedBetween");
  EXPECT_EQ(defects[0].location.line, 23);
}

TEST(NullAssignThenCheck, CallBetweenClean) {
  // use(p) mentions p → pending slot cleared → silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "catCallBetweenClean").empty());
}

TEST(NullAssignThenCheck, BangBadDetects) {
  // !p shape after p = 0 → always true.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "catBangBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "catBangBad");
  EXPECT_EQ(defects[0].location.line, 38);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 570);
}

TEST(NullAssignThenCheck, MallocBadDetects) {
  // p = malloc(4) → NonNull; p == 0 → always false.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "catMallocBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "catMallocBad");
  EXPECT_EQ(defects[0].location.line, 45);
  EXPECT_EQ(defects[0].taxonomy.cwe[0], 571);
}

TEST(NullAssignThenCheck, DeadErrorCheckOverlap) {
  // Documented overlap: T-34 (DEAD_ERROR_CHECK) also fires on the
  // adjacent known-state check (catInitBad) — distinct defect
  // classes (redundant check vs semantically determined), pinned.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "catInitBad");
  ASSERT_TRUE(fn);

  NullAssignThenCheckChecker nac;
  DeadErrorCheckChecker dec;
  AnalysisBudget b1, b2;
  auto nacDefects = nac.analyzeFunction(*fn, b1);
  auto decDefects = dec.analyzeFunction(*fn, b2);
  ASSERT_EQ(nacDefects.size(), 1u);
  EXPECT_EQ(nacDefects[0].checker.id, "KGM-NUL-006");
  EXPECT_EQ(nacDefects[0].location.line, 7);
  ASSERT_EQ(decDefects.size(), 1u);
  EXPECT_EQ(decDefects[0].checker.id, "KGM-LOG-002");
  EXPECT_EQ(decDefects[0].location.line, 7);
}

TEST(NullAssignThenCheck, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "catInitBad");
  auto r2 = runChecker(res.tu, "catInitBad");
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