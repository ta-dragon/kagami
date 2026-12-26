// tests/double_free_test.cpp — KGM-MEM-004 DOUBLE_FREE (T-28).
//
// Spec trace: docs/spec/03-checkers.md (mem category); impl 0003 T-28.
// Fixture kgm_022.c: dfBad / Good / AliasBad / ReallocGood /
// NullGood / ThreeBad. Partition cross-check against kgm_021's
// uafDouble (T-27 silent, T-28 fires).

#include "analysis/budget.h"
#include "checkers/double_free.h"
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
  DoubleFreeChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture(const std::string& name = "kgm_022.c") {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

} // namespace

TEST(DoubleFree, Meta) {
  DoubleFreeChecker c;
  EXPECT_EQ(c.meta().id, "KGM-MEM-004");
  EXPECT_EQ(c.meta().name, "DOUBLE_FREE");
  EXPECT_EQ(c.meta().category, "mem");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().integrity, 2);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(DoubleFree, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dfBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-MEM-004");
  EXPECT_EQ(d.checker.name, "DOUBLE_FREE");
  EXPECT_EQ(d.function, "dfBad");
  EXPECT_EQ(d.location.line, 9); // the second free
  EXPECT_EQ(d.taxonomy.cwe[0], 415);
  ASSERT_EQ(d.taxonomy.standards.size(), 1u);
  EXPECT_EQ(d.taxonomy.standards[0].first, "CERT");
  EXPECT_EQ(d.taxonomy.standards[0].second[0], "MEM03-C");
  EXPECT_EQ(d.integrity, 2);
  EXPECT_EQ(d.impact, Impact::High);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("heap1"), std::string::npos);
  // alloc + free + doublefree events; free BEFORE doublefree.
  int allocSeq = -1, freeSeq = -1, dfSeq = -1;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "alloc" && e.value == "heap1")
      allocSeq = e.seq;
    if (e.kind == "free" && e.value == "heap1")
      freeSeq = e.seq;
    if (e.kind == "doublefree")
      dfSeq = e.seq;
  }
  EXPECT_GE(allocSeq, 0);
  EXPECT_GT(freeSeq, allocSeq);
  EXPECT_GT(dfSeq, freeSeq);
}

TEST(DoubleFree, SingleFreeClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "dfGood").empty());
}

TEST(DoubleFree, AliasDoubleFreeDetects) {
  // free(p); free(q) with q = p → same token.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dfAliasBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "dfAliasBad");
  EXPECT_EQ(defects[0].location.line, 21); // free(q)
  EXPECT_NE(defects[0].notes[0].find("heap1"), std::string::npos);
}

TEST(DoubleFree, ReallocGoodClean) {
  // realloc consumes the old block; free(p) frees the new token once.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "dfReallocGood").empty());
}

TEST(DoubleFree, FreeNullNoOpClean) {
  // p = 0 drops the token → free(p) is free(NULL): legal no-op.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "dfNullGood").empty());
}

TEST(DoubleFree, ThreeFreesTwoDefects) {
  // free ×3 → defects at the 2nd and 3rd frees.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dfThreeBad");
  ASSERT_EQ(defects.size(), 2u);
  EXPECT_EQ(defects[0].location.line, 40); // second free
  EXPECT_EQ(defects[1].location.line, 41); // third free
  EXPECT_EQ(defects[0].function, "dfThreeBad");
  EXPECT_EQ(defects[1].function, "dfThreeBad");
}

TEST(DoubleFree, CrossCheckerPartition) {
  // kgm_021's uafDouble: T-27 (USE_AFTER_FREE) silent — free is not
  // a use; T-28 (DOUBLE_FREE) fires at the second free.
  auto res = parseFixture("kgm_021.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "uafDouble");
  ASSERT_TRUE(fn);

  UseAfterFreeChecker uaf;
  DoubleFreeChecker df;
  AnalysisBudget b1, b2;
  auto uafDefects = uaf.analyzeFunction(*fn, b1);
  auto dfDefects = df.analyzeFunction(*fn, b2);
  EXPECT_TRUE(uafDefects.empty());
  ASSERT_EQ(dfDefects.size(), 1u);
  EXPECT_EQ(dfDefects[0].checker.id, "KGM-MEM-004");
  EXPECT_EQ(dfDefects[0].location.line, 48); // the second free
}

TEST(DoubleFree, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "dfThreeBad");
  auto r2 = runChecker(res.tu, "dfThreeBad");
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
      EXPECT_EQ(r1[i].events[j].value, r2[i].events[j].value);
      EXPECT_EQ(r1[i].events[j].loc.line, r2[i].events[j].loc.line);
    }
  }
}