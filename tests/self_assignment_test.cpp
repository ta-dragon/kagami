// tests/self_assignment_test.cpp — KGM-LOG-005 SELF_ASSIGNMENT
// (T-42). P2 pull-forward 8/8 (T-35…T-42 final).
//
// Spec trace: docs/spec/03-checkers.md (log category); impl 0003
// T-42. Fixture kgm_036.c: saBad / saGood / saCastSelfBad /
// saAliasBad / saCompoundClean / saMemberSilent.

#include "analysis/budget.h"
#include "checkers/self_assignment.h"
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
  SelfAssignmentChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_036.c");
}

} // namespace

TEST(SelfAssignment, Meta) {
  SelfAssignmentChecker c;
  EXPECT_EQ(c.meta().id, "KGM-LOG-005");
  EXPECT_EQ(c.meta().name, "SELF_ASSIGNMENT");
  EXPECT_EQ(c.meta().category, "log");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Low);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(SelfAssignment, BadDetects) {
  // x = x → syntactic self-assignment.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "saBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-LOG-005");
  EXPECT_EQ(d.checker.name, "SELF_ASSIGNMENT");
  EXPECT_EQ(d.function, "saBad");
  EXPECT_EQ(d.location.line, 9); // x = x;
  EXPECT_EQ(d.taxonomy.cwe[0], 697);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Low);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("x"), std::string::npos);
  EXPECT_NE(d.notes[0].find("self-assignment"), std::string::npos);
  // selfassign event with direction/value.
  bool sawEvent = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "selfassign" && e.symbol == "x" && e.value == "x = x")
      sawEvent = true;
  }
  EXPECT_TRUE(sawEvent);
}

TEST(SelfAssignment, GoodClean) {
  // x = 2 → not self.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "saGood").empty());
}

TEST(SelfAssignment, CastSelfBadDetects) {
  // x = (int)x → wrapper descent finds the same-name DeclRef.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "saCastSelfBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "saCastSelfBad");
  EXPECT_EQ(defects[0].location.line, 21);
}

TEST(SelfAssignment, AliasBadDetects) {
  // y = n; y = y → self-assignment at line 28.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "saAliasBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "saAliasBad");
  EXPECT_EQ(defects[0].location.line, 28);
}

TEST(SelfAssignment, CompoundClean) {
  // x += x is read-modify-write, not plain self-assignment →
  // silent (v0: compound ops skipped).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "saCompoundClean").empty());
}

TEST(SelfAssignment, MemberSilentPartition) {
  // s.v = s.v → MemberRef LHS (not DeclRef) → v0 silent (limitation
  // pinned).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "saMemberSilent").empty());
}

TEST(SelfAssignment, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "saBad");
  auto r2 = runChecker(res.tu, "saBad");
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