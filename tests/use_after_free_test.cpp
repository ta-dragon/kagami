// tests/use_after_free_test.cpp — KGM-MEM-003 USE_AFTER_FREE (T-27).
//
// Spec trace: docs/spec/03-checkers.md (mem category); impl 0003 T-27.
// Fixture kgm_021.c: uafBad / Good / MemberBad / AliasBad /
// ReallocGood / Double (T-28 partition).

#include "analysis/budget.h"
#include "checkers/use_after_free.h"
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
  UseAfterFreeChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_021.c");
}

} // namespace

TEST(UseAfterFree, Meta) {
  UseAfterFreeChecker c;
  EXPECT_EQ(c.meta().id, "KGM-MEM-003");
  EXPECT_EQ(c.meta().name, "USE_AFTER_FREE");
  EXPECT_EQ(c.meta().category, "mem");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().integrity, 2);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(UseAfterFree, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uafBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-MEM-003");
  EXPECT_EQ(d.checker.name, "USE_AFTER_FREE");
  EXPECT_EQ(d.function, "uafBad");
  EXPECT_EQ(d.location.line, 12); // the *p after free
  EXPECT_EQ(d.taxonomy.cwe[0], 416);
  EXPECT_EQ(d.integrity, 2);
  EXPECT_EQ(d.impact, Impact::High);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("heap1"), std::string::npos);
  // alloc + free + uaf events, free BEFORE uaf (ordering).
  int allocSeq = -1, freeSeq = -1, uafSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "alloc" && e.value == "heap1")
      allocSeq = e.seq;
    if (e.kind == "free" && e.value == "heap1")
      freeSeq = e.seq;
    if (e.kind == "uaf")
      uafSeq = e.seq;
  }
  EXPECT_GE(allocSeq, 0);
  EXPECT_GT(freeSeq, allocSeq);
  EXPECT_GT(uafSeq, freeSeq);
}

TEST(UseAfterFree, UseBeforeFreeClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uafGood").empty());
}

TEST(UseAfterFree, MemberUseDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uafMemberBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "uafMemberBad");
  EXPECT_EQ(defects[0].location.line, 26); // p->v after free
  EXPECT_EQ(defects[0].integrity, 2);
}

TEST(UseAfterFree, DanglingAliasDetects) {
  // free(p) then *q where q aliases p → same token, freed.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "uafAliasBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "uafAliasBad");
  EXPECT_EQ(defects[0].location.line, 33); // *q
  EXPECT_NE(defects[0].notes[0].find("heap1"), std::string::npos);
}

TEST(UseAfterFree, ReallocNewTokenClean) {
  // free → realloc-assign (new token) → use of the NEW object: clean.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uafReallocGood").empty());
}

TEST(UseAfterFree, DoubleFreeSilentPartition) {
  // free is NOT a use: the second free(p) belongs to DOUBLE_FREE
  // (T-28). This checker stays silent.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "uafDouble").empty());
}

TEST(UseAfterFree, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "uafBad");
  auto r2 = runChecker(res.tu, "uafBad");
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