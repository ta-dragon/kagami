// tests/leak_test.cpp  EKGM-MEM-001 LEAK (T-26).
//
// Spec trace: docs/spec/03-checkers.md (mem category); impl 0003 T-26.
// Fixture kgm_020.c: leakBad / Good / Reassign / BranchGood /
// AliasGood / NullBad / ReallocGood.

#include "analysis/budget.h"
#include "checkers/leak.h"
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
  LeakChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_020.c");
}

} // namespace

TEST(Leak, Meta) {
  LeakChecker c;
  EXPECT_EQ(c.meta().id, "KGM-MEM-001");
  EXPECT_EQ(c.meta().name, "LEAK");
  EXPECT_EQ(c.meta().category, "mem");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().integrity, 2);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(Leak, BadPairDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "leakBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-MEM-001");
  EXPECT_EQ(d.checker.name, "LEAK");
  EXPECT_EQ(d.function, "leakBad");
  EXPECT_EQ(d.location.line, 7); // the malloc site
  EXPECT_EQ(d.taxonomy.cwe[0], 401);
  EXPECT_EQ(d.taxonomy.standards.size(), 1u);
  EXPECT_EQ(d.taxonomy.standards[0].first, "CERT");
  EXPECT_EQ(d.integrity, 2);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("heap1"), std::string::npos);
  // alloc event + leak event present.
  bool sawAlloc = false, sawLeak = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "alloc" && e.symbol == "p" && e.value == "heap1")
      sawAlloc = true;
    if (e.kind == "leak")
      sawLeak = true;
  }
  EXPECT_TRUE(sawAlloc);
  EXPECT_TRUE(sawLeak);
}

TEST(Leak, FreedClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "leakGood").empty());
}

TEST(Leak, ReassignLeaksBoth) {
  // Two allocations, neither freed ↁE2 defects at the malloc sites.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "leakReassign");
  ASSERT_EQ(defects.size(), 2u);
  // Walk order: heap1 (line 19) then heap2 (line 20).
  EXPECT_EQ(defects[0].location.line, 20);
  EXPECT_EQ(defects[1].location.line, 21);
  EXPECT_NE(defects[0].notes[0], defects[1].notes[0]); // different tokens
}

TEST(Leak, BranchThatSkipsFreeLeaks) {
  // `if (n > 0) free(p);` leaks the block when n <= 0 (T-79).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_EQ(runChecker(res.tu, "leakBranchGood").size(), 1u);
}

TEST(Leak, AliasFreeClean) {
  // free(q) where q aliases p ↁEsame token freed.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "leakAliasGood").empty());
}

TEST(Leak, NullWithoutFreeLeaks) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "leakNullBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "leakNullBad");
  EXPECT_EQ(defects[0].location.line, 37); // the malloc site
  EXPECT_NE(defects[0].notes[0].find("heap1"), std::string::npos);
}

TEST(Leak, ReallocConsumesOldBlock) {
  // realloc(p, 8) marks the old block freed; the new one is freed.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "leakReallocGood").empty());
}

TEST(Leak, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "leakReassign");
  auto r2 = runChecker(res.tu, "leakReassign");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 2u);
  for (size_t i = 0; i < r1.size(); ++i) {
    EXPECT_EQ(r1[i].location.line, r2[i].location.line);
    EXPECT_EQ(r1[i].location.column, r2[i].location.column);
    EXPECT_EQ(r1[i].integrity, r2[i].integrity);
    EXPECT_EQ(r1[i].notes, r2[i].notes);
    ASSERT_EQ(r1[i].events.size(), r2[i].events.size());
    for (size_t j = 0; j < r1[i].events.size(); ++j) {
      EXPECT_EQ(r1[i].events[j].seq, r2[i].events[j].seq);
      EXPECT_EQ(r1[i].events[j].kind, r2[i].events[j].kind);
      EXPECT_EQ(r1[i].events[j].symbol, r2[i].events[j].symbol);
      EXPECT_EQ(r1[i].events[j].value, r2[i].events[j].value);
    }
  }
}