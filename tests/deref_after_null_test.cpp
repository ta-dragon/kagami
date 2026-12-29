// tests/deref_after_null_test.cpp — KGM-NUL-003 DEREF_AFTER_NULL (T-24).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003 T-24.
// Fixture kgm_018.c: afterNullBad / Good / Checked / MemberBad /
// neverValid (T-22 partition).

#include "analysis/budget.h"
#include "checkers/deref_after_null.h"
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
  DerefAfterNullChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_018.c");
}

} // namespace

TEST(DerefAfterNull, Meta) {
  DerefAfterNullChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-003");
  EXPECT_EQ(c.meta().name, "DEREF_AFTER_NULL");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(DerefAfterNull, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "afterNullBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-003");
  EXPECT_EQ(d.checker.name, "DEREF_AFTER_NULL");
  EXPECT_EQ(d.function, "afterNullBad");
  EXPECT_EQ(d.location.line, 12); // the second *p
  EXPECT_EQ(d.taxonomy.cwe[0], 476);
  EXPECT_EQ(d.taxonomy.standards.size(), 1u);
  EXPECT_EQ(d.taxonomy.standards[0].first, "CERT");
  EXPECT_EQ(d.integrity, 3); // straight-line proven
  EXPECT_EQ(d.impact, Impact::High);
  // Note mentions the pointer.
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p"), std::string::npos);
  // deref event for p present.
  bool sawDeref = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "deref" && e.symbol == "p")
      sawDeref = true;
  }
  EXPECT_TRUE(sawDeref);
  // Event order: assign p (malloc), assign x, deref, assign y, ...
  // The deref event must come after the null assignment event.
  int nullAssignSeq = -1, derefSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "assign" && e.symbol == "p" && nullAssignSeq < 0)
      nullAssignSeq = e.seq; // first p assign (malloc)
    if (e.kind == "deref")
      derefSeq = e.seq;
  }
  EXPECT_GE(derefSeq, nullAssignSeq);
}

TEST(DerefAfterNull, GoodPairReassignedClean) {
  // p = 0 then p = malloc before the deref → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "afterNullGood").empty());
}

TEST(DerefAfterNull, CheckThatCannotPassDetects) {
  // `p = 0; if (p != 0) p = malloc(4);` never takes the branch, so the deref
  // is of the assigned null on every path (T-79).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_EQ(runChecker(res.tu, "afterNullChecked").size(), 1u);
}

TEST(DerefAfterNull, MemberDerefDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "afterNullMemberBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "afterNullMemberBad");
  EXPECT_EQ(defects[0].location.line, 39); // p->v after null
  EXPECT_EQ(defects[0].integrity, 3);
}

TEST(DerefAfterNull, NeverValidSilentPartition) {
  // p null from the start (no prior valid) → FORWARD_NULL's job,
  // DEREF_AFTER_NULL stays silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "neverValid").empty());
}

TEST(DerefAfterNull, CrossCheckerPartition) {
  // Partition contract pinned in one place:
  //  - neverValid (null from the start): FORWARD_NULL fires,
  //    DEREF_AFTER_NULL stays silent (no prior valid).
  //  - afterNullBad (valid → null → deref): both fire.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  NullForwardChecker nf;
  DerefAfterNullChecker dan;

  ir::Node* fn = findFn(res.tu, "neverValid");
  ASSERT_TRUE(fn);
  AnalysisBudget b1, b2;
  auto nfDefects = nf.analyzeFunction(*fn, b1);
  auto danDefects = dan.analyzeFunction(*fn, b2);
  EXPECT_EQ(nfDefects.size(), 1u);
  EXPECT_EQ(nfDefects[0].checker.id, "KGM-NUL-001");
  EXPECT_TRUE(danDefects.empty());

  ir::Node* fn2 = findFn(res.tu, "afterNullBad");
  ASSERT_TRUE(fn2);
  AnalysisBudget b3, b4;
  auto nf2 = nf.analyzeFunction(*fn2, b3);
  auto dan2 = dan.analyzeFunction(*fn2, b4);
  EXPECT_EQ(nf2.size(), 1u);
  EXPECT_EQ(dan2.size(), 1u);
  EXPECT_EQ(dan2[0].checker.id, "KGM-NUL-003");
}

TEST(DerefAfterNull, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "afterNullBad");
  auto r2 = runChecker(res.tu, "afterNullBad");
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