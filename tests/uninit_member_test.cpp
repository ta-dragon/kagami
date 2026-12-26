// tests/uninit_member_test.cpp — KGM-UNINIT-003 UNINIT_MEMBER
// (T-41).
//
// Spec trace: docs/spec/03-checkers.md (uninit category); impl 0003
// T-41. Fixture kgm_035.c: umBad / umInitListGood / umFieldAssignGood
// / umPartialBad / umCopyGood / umParamClean / umDoubleBad.

#include "analysis/budget.h"
#include "checkers/uninit_member.h"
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
  UninitMemberChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_035.c");
}

} // namespace

TEST(UninitMember, Meta) {
  UninitMemberChecker c;
  EXPECT_EQ(c.meta().id, "KGM-UNINIT-003");
  EXPECT_EQ(c.meta().name, "UNINIT_MEMBER");
  EXPECT_EQ(c.meta().category, "uninit");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(UninitMember, BadDetects) {
  // struct P p; return p.a; → member read uninit.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "umBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-UNINIT-003");
  EXPECT_EQ(d.checker.name, "UNINIT_MEMBER");
  EXPECT_EQ(d.function, "umBad");
  EXPECT_EQ(d.location.line, 10); // return p.a;
  EXPECT_EQ(d.taxonomy.cwe[0], 457);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("p.a"), std::string::npos);
  // decl + uninit events; decl BEFORE uninit.
  int declSeq = -1, uninitSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "decl" && e.symbol == "p")
      declSeq = e.seq;
    if (e.kind == "uninit" && e.symbol == "p.a")
      uninitSeq = e.seq;
  }
  EXPECT_GE(declSeq, 0);
  EXPECT_GT(uninitSeq, declSeq);
}

TEST(UninitMember, InitListGoodClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "umInitListGood").empty());
}

TEST(UninitMember, FieldAssignGoodClean) {
  // p.a = 5 then read p.a → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "umFieldAssignGood").empty());
}

TEST(UninitMember, PartialBadDetects) {
  // p.a = 5; return p.b → b still uninit.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "umPartialBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "umPartialBad");
  EXPECT_EQ(defects[0].location.line, 27);
  EXPECT_NE(defects[0].notes[0].find("p.b"), std::string::npos);
}

TEST(UninitMember, CopyGoodClean) {
  // struct P q = p (copy of a fully-initialized p) → clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "umCopyGood").empty());
}

TEST(UninitMember, ParamClean) {
  // Parameter: assumed initialized.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "umParamClean").empty());
}

TEST(UninitMember, DoubleBadTwoDefects) {
  // p.a + p.b → both uninit → 2 defects (dedup per member).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "umDoubleBad");
  ASSERT_EQ(defects.size(), 2u);
  EXPECT_EQ(defects[0].function, "umDoubleBad");
  EXPECT_EQ(defects[1].function, "umDoubleBad");
  EXPECT_EQ(defects[0].location.line, 42);
  EXPECT_EQ(defects[1].location.line, 42);
  EXPECT_NE(defects[0].notes[0], defects[1].notes[0]); // p.a vs p.b
}

TEST(UninitMember, UninitScalarOverlap) {
  // Documented overlap: T-29 (UNINIT_SCALAR) also reports the base
  // DeclRef read in `return p.a;` — distinct granularity (scalar vs
  // member), pinned.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "umBad");
  ASSERT_TRUE(fn);

  UninitMemberChecker um;
  UninitScalarChecker sc;
  AnalysisBudget b1, b2;
  auto umDefects = um.analyzeFunction(*fn, b1);
  auto scDefects = sc.analyzeFunction(*fn, b2);
  ASSERT_EQ(umDefects.size(), 1u);
  EXPECT_EQ(umDefects[0].checker.id, "KGM-UNINIT-003");
  EXPECT_EQ(umDefects[0].location.line, 10);
  ASSERT_EQ(scDefects.size(), 1u);
  EXPECT_EQ(scDefects[0].checker.id, "KGM-UNINIT-001");
  EXPECT_EQ(scDefects[0].location.line, 10);
}

TEST(UninitMember, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "umDoubleBad");
  auto r2 = runChecker(res.tu, "umDoubleBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 2u);
  for (size_t i = 0; i < r1.size(); ++i) {
    EXPECT_EQ(r1[i].location.line, r2[i].location.line);
    EXPECT_EQ(r1[i].location.column, r2[i].location.column);
    EXPECT_EQ(r1[i].integrity, r2[i].integrity);
    EXPECT_EQ(r1[i].impact, r2[i].impact);
    EXPECT_EQ(r1[i].notes, r2[i].notes);
    ASSERT_EQ(r1[i].events.size(), r2[i].events.size());
    for (size_t j = 0; j < r1[i].events.size(); ++j) {
      EXPECT_EQ(r1[i].events[j].seq, r2[i].events[j].seq);
      EXPECT_EQ(r1[i].events[j].kind, r2[i].events[j].kind);
      EXPECT_EQ(r1[i].events[j].symbol, r2[i].events[j].symbol);
      EXPECT_EQ(r1[i].events[j].loc.line, r2[i].events[j].loc.line);
    }
  }
}