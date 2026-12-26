// tests/executor_test.cpp — symbolic executor skeleton (T-12).
//
// Spec trace: docs/spec/02-architecture.md §4; impl 0003 T-12.
// Fixture kgm_008.c: straightConst (folding) / straightSym (symbolic).

#include "analysis/budget.h"
#include "engine/executor.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::engine;
using namespace kagami::midend;

namespace {

ir::Node* findFn(ir::TranslationUnit& tu, const std::string& name) {
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == name)
      return fn;
  }
  return nullptr;
}

std::unique_ptr<Cfg> cfgOf(ir::TranslationUnit& tu, const std::string& name) {
  ir::Node* fn = findFn(tu, name);
  EXPECT_TRUE(fn) << name;
  return fn ? buildCfg(fn) : nullptr;
}

frontend::ParseResult parseFixture(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

} // namespace

TEST(SymExec, StraightLineConstFolding) {
  auto res = parseFixture("kgm_008.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "straightConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "straightConst");

  AnalysisBudget budget; // unlimited
  ExecResult r = executeFunction(*cfg, *fn, budget);

  // c = 40; d = c + 2 → 42.
  auto it = r.finalState.find("d");
  ASSERT_TRUE(it != r.finalState.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 42);
  auto c = r.finalState.find("c");
  ASSERT_TRUE(c != r.finalState.end());
  EXPECT_TRUE(c->second.isConst());
  EXPECT_EQ(c->second.constVal, 40);
  // Param stays symbolic.
  auto a = r.finalState.find("a");
  ASSERT_TRUE(a != r.finalState.end());
  EXPECT_FALSE(a->second.isConst());
  EXPECT_EQ(a->second.expr, "a");
  EXPECT_FALSE(r.budgetExhausted);
  EXPECT_GT(r.steps, 0u);
}

TEST(SymExec, StraightLineSymbolicPropagation) {
  auto res = parseFixture("kgm_008.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "straightSym");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "straightSym");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);

  // x = a + 1 → symbolic "(a + 1)".
  auto it = r.finalState.find("x");
  ASSERT_TRUE(it != r.finalState.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "(a + 1)");
}

TEST(SymExec, BudgetCutoff) {
  auto res = parseFixture("kgm_008.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "straightConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "straightConst");

  AnalysisBudget budget;
  budget.steps = 1; // one statement only
  ExecResult r = executeFunction(*cfg, *fn, budget);
  EXPECT_TRUE(r.budgetExhausted);
  EXPECT_EQ(r.steps, 1u);
  // First statement (int c = 40;) executed; later ones may not be.
  EXPECT_LE(r.steps, 2u);
}

TEST(SymExec, ErrorPathsAndDeterminism) {
  auto res = parseFixture("kgm_008.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "straightConst");
  ASSERT_TRUE(fn);

  // Empty CFG → empty result, no crash.
  Cfg bare;
  AnalysisBudget b0;
  ExecResult rb = executeFunction(bare, *fn, b0);
  EXPECT_TRUE(rb.finalState.empty());
  EXPECT_FALSE(rb.budgetExhausted);

  // Non-Function input → empty.
  auto cfg = cfgOf(res.tu, "straightSym");
  ASSERT_TRUE(cfg);
  const ir::Node* body = nullptr;
  for (ir::Node* k : fn->kids) {
    if (k && k->kind == ir::Node::Kind::Compound)
      body = k;
  }
  ASSERT_TRUE(body);
  AnalysisBudget b1;
  ExecResult rn = executeFunction(*cfg, *body, b1);
  EXPECT_TRUE(rn.finalState.empty());

  // Determinism: same inputs → identical final state rendering.
  auto cfg2 = cfgOf(res.tu, "straightConst");
  ASSERT_TRUE(cfg2);
  AnalysisBudget b2, b3;
  ExecResult r1 = executeFunction(*cfg2, *fn, b2);
  ExecResult r2 = executeFunction(*cfg2, *fn, b3);
  ASSERT_EQ(r1.finalState.size(), r2.finalState.size());
  for (auto [name, v1] : r1.finalState) {
    auto it = r2.finalState.find(name);
    ASSERT_TRUE(it != r2.finalState.end());
    EXPECT_EQ(v1.kind, it->second.kind);
    EXPECT_EQ(v1.constVal, it->second.constVal);
    EXPECT_EQ(v1.expr, it->second.expr);
  }
}
