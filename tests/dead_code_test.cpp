// tests/dead_code_test.cpp — KGM-LOG-001 DEAD_CODE (T-33).
//
// Spec trace: docs/spec/03-checkers.md (log category); impl 0003
// T-33. Fixture kgm_027.c: dcAfterReturn / dcClean / dcGotoBad /
// dcGotoGood / dcUnreachableCond.

#include "analysis/budget.h"
#include "checkers/dead_code.h"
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
  DeadCodeChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

frontend::ParseResult parseFixture() {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_027.c");
}

} // namespace

TEST(DeadCode, Meta) {
  DeadCodeChecker c;
  EXPECT_EQ(c.meta().id, "KGM-LOG-001");
  EXPECT_EQ(c.meta().name, "DEAD_CODE");
  EXPECT_EQ(c.meta().category, "log");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().engine, EngineKind::Dataflow);
  EXPECT_EQ(c.meta().integrity, 3);
  EXPECT_EQ(c.meta().impact, Impact::Low);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(DeadCode, AfterReturnDetects) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dcAfterReturn");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-LOG-001");
  EXPECT_EQ(d.checker.name, "DEAD_CODE");
  EXPECT_EQ(d.function, "dcAfterReturn");
  EXPECT_EQ(d.location.line, 6); // int y = 2; (block start)
  EXPECT_EQ(d.taxonomy.cwe[0], 561);
  EXPECT_EQ(d.integrity, 3);
  EXPECT_EQ(d.impact, Impact::Low);
  ASSERT_FALSE(d.notes.empty());
  EXPECT_NE(d.notes[0].find("unreachable"), std::string::npos);
  // One "dead" event at the block start.
  ASSERT_EQ(d.events.size(), 1u);
  EXPECT_EQ(d.events[0].kind, "dead");
  EXPECT_EQ(d.events[0].loc.line, 6);
  EXPECT_EQ(d.events[0].value, "2"); // two statements in the block
}

TEST(DeadCode, CleanPairClean) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "dcClean").empty());
}

TEST(DeadCode, GotoBadDetects) {
  // goto done; n = 5; done: — the n = 5 block has no incoming edge
  // (the CFG builder terminates a block at a forward goto too).
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dcGotoBad");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "dcGotoBad");
  EXPECT_EQ(defects[0].location.line, 17); // n = 5;
  EXPECT_NE(defects[0].notes[0].find("unreachable"), std::string::npos);
  ASSERT_FALSE(defects[0].events.empty());
  EXPECT_EQ(defects[0].events[0].kind, "dead");
}

TEST(DeadCode, GotoGoodClean) {
  // if (n) goto done; n = 5; done: — n = 5 reachable via the false
  // path, label reachable via goto + fallthrough.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "dcGotoGood").empty());
}

TEST(DeadCode, UnreachableCondDetects) {
  // if/else both return → the after-if block is unreachable.
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "dcUnreachableCond");
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(defects[0].function, "dcUnreachableCond");
  EXPECT_EQ(defects[0].location.line, 35); // int z = 3;
}

TEST(DeadCode, Determinism) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "dcAfterReturn");
  auto r2 = runChecker(res.tu, "dcAfterReturn");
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