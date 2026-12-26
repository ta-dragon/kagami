// tests/resource_leak_test.cpp — KGM-MEM-002 RESOURCE_LEAK (T-37).
//
// Spec trace: docs/spec/03-checkers.md (mem category); impl 0003
// T-37. Fixture kgm_031.c: rlFileBad / Good / rlFdBad / Good /
// rlReassignBad / rlAliasGood / rlBothBad (T-26 partition).

#include "analysis/budget.h"
#include "checkers/leak.h"
#include "checkers/resource_leak.h"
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
  ResourceLeakChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_031.c");
}

} // namespace

TEST(ResourceLeak, Meta) {
  ResourceLeakChecker c;
  EXPECT_EQ(c.meta().id, "KGM-MEM-002");
  EXPECT_EQ(c.meta().name, "RESOURCE_LEAK");
  EXPECT_EQ(c.meta().category, "mem");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().integrity, 2);
  EXPECT_EQ(c.meta().impact, Impact::Medium);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(ResourceLeak, FileBadDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "rlFileBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-MEM-002");
  EXPECT_EQ(d.checker.name, "RESOURCE_LEAK");
  EXPECT_EQ(d.function, "rlFileBad");
  EXPECT_EQ(d.location.line, 10); // the fopen site
  EXPECT_EQ(d.taxonomy.cwe[0], 404);
  EXPECT_EQ(d.integrity, 2);
  EXPECT_EQ(d.impact, Impact::Medium);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("res1"), std::string::npos);
  // acquire event + leak event present.
  bool sawAcquire = false, sawLeak = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "acquire" && e.symbol == "f" && e.value == "res1")
      sawAcquire = true;
    if (e.kind == "leak")
      sawLeak = true;
  }
  EXPECT_TRUE(sawAcquire);
  EXPECT_TRUE(sawLeak);
}

TEST(ResourceLeak, FileGoodClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "rlFileGood").empty());
}

TEST(ResourceLeak, FdBadDetects) {
  // int fd token: open without close.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "rlFdBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "rlFdBad");
  EXPECT_EQ(defects[0].location.line, 25);
  EXPECT_NE(defects[0].notes[0].find("res1"), std::string::npos);
}

TEST(ResourceLeak, FdGoodClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "rlFdGood").empty());
}

TEST(ResourceLeak, ReassignLeaksFirst) {
  // f = fopen a; f = fopen b; fclose(f) — the SECOND handle is
  // closed, the FIRST leaks.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "rlReassignBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "rlReassignBad");
  EXPECT_EQ(defects[0].location.line, 36); // the first fopen
  EXPECT_NE(defects[0].notes[0].find("res1"), std::string::npos);
}

TEST(ResourceLeak, AliasCloseClean) {
  // fclose(g) where g aliases f → same token released.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "rlAliasGood").empty());
}

TEST(ResourceLeak, CrossCheckerPartition) {
  // rlBothBad: malloc + fopen. T-26 (LEAK) reports the malloc at
  // line 50 (freed... wait, free(p) runs — so T-26 is clean and
  // T-37 reports the fopen at line 51).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "rlBothBad");
  ASSERT_TRUE(fn);

  LeakChecker lk;
  ResourceLeakChecker rl;
  AnalysisBudget b1, b2;
  auto lkDefects = lk.analyzeFunction(*fn, b1);
  auto rlDefects = rl.analyzeFunction(*fn, b2);
  // free(p) releases the malloc token → T-26 clean.
  EXPECT_TRUE(lkDefects.empty());
  // fopen never closed → T-37 fires at line 51.
  ASSERT_EQ(rlDefects.size(), 1u);
  EXPECT_EQ(rlDefects[0].checker.id, "KGM-MEM-002");
  EXPECT_EQ(rlDefects[0].location.line, 51);
}

TEST(ResourceLeak, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "rlReassignBad");
  auto r2 = runChecker(res.tu, "rlReassignBad");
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