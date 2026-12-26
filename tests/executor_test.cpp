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

// ---------------------------------------------------------------------------
// T-13: branch modeling + integrity (kgm_009.c)
// ---------------------------------------------------------------------------

TEST(SymExec, BranchPaths) {
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "branchKnown");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "branchKnown");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);

  // if/else forks two paths; the join merges them (T-14) into one final
  // path with r = (1 | 2).
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("r");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_NE(it->second.expr.find("1"), std::string::npos);
  EXPECT_NE(it->second.expr.find("2"), std::string::npos);
  EXPECT_TRUE(r.merged);
  // Branch facts recorded.
  ASSERT_FALSE(r.paths[0].branches.empty());
  // Symbolic condition (n > 0) → integrity 3.
  EXPECT_EQ(r.integrity, 3);
  EXPECT_GE(r.pathsExplored, 4u); // entry, then, else, after-if ×2
}

TEST(SymExec, ConstBranchIntegrity4) {
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "branchConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "branchConst");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);

  // 40 > 2 is constant-known → integrity stays 4; arms merge (T-14).
  ASSERT_EQ(r.paths.size(), 1u);
  EXPECT_EQ(r.integrity, 4);
  auto it = r.paths[0].vars.find("r");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst()); // (1 | 2)
  // The branch fact is marked const-known.
  ASSERT_FALSE(r.paths[0].branches.empty());
  EXPECT_TRUE(r.paths[0].branches[0].constKnown);
}

TEST(SymExec, LoopIterationCap) {
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "loopInt");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "loopInt");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);

  // Symbolic n: loop runs until the iteration cap → truncation.
  EXPECT_TRUE(r.truncated);
  EXPECT_EQ(r.integrity, 2);       // symbolic branch + truncation
  EXPECT_LE(r.pathsExplored, 64u); // path cap respected
  EXPECT_FALSE(r.budgetExhausted);
  // Terminal block state merged across iterations (T-14).
  EXPECT_GE(r.paths.size(), 1u);
  EXPECT_TRUE(r.merged);
}

TEST(SymExec, BranchBudgetCutoff) {
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "branchKnown");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "branchKnown");

  AnalysisBudget budget;
  budget.steps = 1;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  EXPECT_TRUE(r.budgetExhausted);
  EXPECT_EQ(r.integrity, 1); // budget cut wins over everything
  EXPECT_EQ(r.steps, 1u);
}

TEST(SymExec, BranchDeterminism) {
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "branchKnown");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "branchKnown");

  AnalysisBudget b1, b2;
  ExecResult r1 = executeFunction(*cfg, *fn, b1);
  ExecResult r2 = executeFunction(*cfg, *fn, b2);
  EXPECT_EQ(r1.pathsExplored, r2.pathsExplored);
  EXPECT_EQ(r1.integrity, r2.integrity);
  ASSERT_EQ(r1.paths.size(), r2.paths.size());
  for (size_t i = 0; i < r1.paths.size(); ++i) {
    ASSERT_EQ(r1.paths[i].vars.size(), r2.paths[i].vars.size());
    for (auto [name, v1] : r1.paths[i].vars) {
      auto it = r2.paths[i].vars.find(name);
      ASSERT_TRUE(it != r2.paths[i].vars.end());
      EXPECT_EQ(v1.kind, it->second.kind);
      EXPECT_EQ(v1.expr, it->second.expr);
    }
  }
}

// ---------------------------------------------------------------------------
// T-14: state merge (join)
// ---------------------------------------------------------------------------

TEST(SymExec, MergeJoinStatesUnit) {
  SymValue c1;
  c1.kind = SymValue::Kind::Const;
  c1.constVal = 1;
  c1.expr = "1";
  SymValue c2;
  c2.kind = SymValue::Kind::Const;
  c2.constVal = 2;
  c2.expr = "2";
  SymValue sx;
  sx.kind = SymValue::Kind::Symbolic;
  sx.expr = "x";

  SymState a{{"r", c1}, {"x", sx}};
  SymState b{{"r", c2}};

  SymState j = joinStates(a, b);
  ASSERT_EQ(j.size(), 2u);
  // r: 1 vs 2 → symbolic top "(1 | 2)".
  EXPECT_FALSE(j["r"].isConst());
  EXPECT_EQ(j["r"].expr, "(1 | 2)");
  // x: only on one side → kept.
  EXPECT_EQ(j["x"].expr, "x");

  // Identity: joining a state with itself is a no-op.
  EXPECT_EQ(joinStates(a, a), a);
  // operator== sanity.
  EXPECT_TRUE(c1 == c1);
  EXPECT_FALSE(c1 == c2);
}

TEST(SymExec, MergeSameValueConverges) {
  // Both arms assign r = 7 → join converges → no merge, r stays const.
  auto res = parseFixture("kgm_009.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "sameVals");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "sameVals");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("r");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 7);
  EXPECT_FALSE(r.merged);    // converged duplicate discarded
  EXPECT_EQ(r.integrity, 3); // symbolic branch (n > 0)
}

// ---------------------------------------------------------------------------
// T-15: call model v0 (kgm_010.c)
// ---------------------------------------------------------------------------

TEST(SymExec, CallsMallocHeapToken) {
  auto res = parseFixture("kgm_010.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "allocFn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "allocFn");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("p");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "heap1"); // first allocation token
}

TEST(SymExec, CallsAbsFolding) {
  auto res = parseFixture("kgm_010.c");
  ASSERT_TRUE(res.ok) << res.error;

  // abs(-5): unary minus folds to -5, abs summary -> 5.
  auto cfg = cfgOf(res.tu, "absConstFn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "absConstFn");
  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("r");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 5);

  // abs(a): symbolic argument -> symbolic "(abs a)".
  auto cfg2 = cfgOf(res.tu, "absSymFn");
  ASSERT_TRUE(cfg2);
  ir::Node* fn2 = findFn(res.tu, "absSymFn");
  AnalysisBudget budget2;
  ExecResult r2 = executeFunction(*cfg2, *fn2, budget2);
  ASSERT_EQ(r2.paths.size(), 1u);
  auto it2 = r2.paths[0].vars.find("r");
  ASSERT_TRUE(it2 != r2.paths[0].vars.end());
  EXPECT_FALSE(it2->second.isConst());
  EXPECT_EQ(it2->second.expr, "(abs a)");
}

TEST(SymExec, CallsUnknownCalleeSymbolic) {
  auto res = parseFixture("kgm_010.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "unknownFn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "unknownFn");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("r");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "(mylen a)");
}

TEST(SymExec, CallsDeterminism) {
  // Heap tokens are per-run deterministic.
  auto res = parseFixture("kgm_010.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "allocFn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "allocFn");

  AnalysisBudget b1, b2;
  ExecResult r1 = executeFunction(*cfg, *fn, b1);
  ExecResult r2 = executeFunction(*cfg, *fn, b2);
  ASSERT_EQ(r1.paths.size(), r2.paths.size());
  EXPECT_EQ(r1.paths[0].vars["p"].expr, r2.paths[0].vars["p"].expr);
  EXPECT_EQ(r1.paths[0].vars["p"].expr, "heap1");
}

// ---------------------------------------------------------------------------
// T-16: memory model v0 (kgm_011.c)
// ---------------------------------------------------------------------------

TEST(SymExec, MemFieldStoreLoad) {
  auto res = parseFixture("kgm_011.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "memFieldStoreLoad");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "memFieldStoreLoad");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  // x = p->v after p->v = 42 → const 42.
  auto it = r.paths[0].vars.find("x");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 42);
  // Heap snapshot: object heap1 with both fields.
  ASSERT_EQ(r.heap.size(), 1u);
  auto h = r.heap.find("heap1");
  ASSERT_TRUE(h != r.heap.end());
  ASSERT_EQ(h->second.fields.size(), 2u);
  EXPECT_TRUE(h->second.fields["v"].isConst());
  EXPECT_EQ(h->second.fields["v"].constVal, 42);
  EXPECT_EQ(h->second.fields["w"].constVal, 7);
  EXPECT_FALSE(h->second.freed);
}

TEST(SymExec, MemUninitFieldSymbolic) {
  auto res = parseFixture("kgm_011.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "memUninitField");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "memUninitField");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  // p->w never stored → symbolic "(heap1.w)".
  auto it = r.paths[0].vars.find("x");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "(heap1.w)");
}

TEST(SymExec, MemFreeInvalidates) {
  auto res = parseFixture("kgm_011.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "memFreeFn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "memFreeFn");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.heap.size(), 1u);
  auto h = r.heap.find("heap1");
  ASSERT_TRUE(h != r.heap.end());
  EXPECT_TRUE(h->second.freed); // free(p) observed
}

TEST(SymExec, MemFreeThenUseFieldsPersist) {
  // v0: freed object's fields stay readable (the use-after-free report
  // itself is a checker job, T-21+).
  auto res = parseFixture("kgm_011.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "memFreeThenUse");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "memFreeThenUse");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("x");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 3);
  auto h = r.heap.find("heap1");
  ASSERT_TRUE(h != r.heap.end());
  EXPECT_TRUE(h->second.freed);
}

TEST(SymExec, MemDeterminism) {
  auto res = parseFixture("kgm_011.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "memFieldStoreLoad");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "memFieldStoreLoad");

  AnalysisBudget b1, b2;
  ExecResult r1 = executeFunction(*cfg, *fn, b1);
  ExecResult r2 = executeFunction(*cfg, *fn, b2);
  EXPECT_EQ(r1.heap.size(), r2.heap.size());
  for (auto [tok, o1] : r1.heap) {
    auto h = r2.heap.find(tok);
    ASSERT_TRUE(h != r2.heap.end());
    EXPECT_EQ(o1.freed, h->second.freed);
    EXPECT_EQ(o1.fields.size(), h->second.fields.size());
    for (auto [f, v1] : o1.fields) {
      auto fv = h->second.fields.find(f);
      ASSERT_TRUE(fv != h->second.fields.end());
      EXPECT_EQ(v1.expr, fv->second.expr);
      EXPECT_EQ(v1.constVal, fv->second.constVal);
    }
  }
}

// ---------------------------------------------------------------------------
// T-17: interprocedural v0 (kgm_012.c)
// ---------------------------------------------------------------------------

namespace {

std::map<std::string, const ir::Node*> buildInterproc(ir::TranslationUnit& tu) {
  std::map<std::string, const ir::Node*> m;
  for (ir::Node* fn : ir::collectFunctions(tu))
    m[fn->name] = fn;
  return m;
}

} // namespace

TEST(SymExec, InterprocReturnConst) {
  auto res = parseFixture("kgm_012.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "useConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "useConst");
  auto table = buildInterproc(res.tu);

  ExecutorOptions opts;
  opts.interproc = &table;
  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget, opts);
  ASSERT_EQ(r.paths.size(), 1u);
  // return plus(3) → plus summary "a + 1" with a=3 → 4.
  auto it = r.paths[0].vars.find("return");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_TRUE(it->second.isConst());
  EXPECT_EQ(it->second.constVal, 4);
}

TEST(SymExec, InterprocReturnSymbolic) {
  auto res = parseFixture("kgm_012.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "useRet");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "useRet");
  auto table = buildInterproc(res.tu);

  ExecutorOptions opts;
  opts.interproc = &table;
  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget, opts);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("return");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "(a + 1)");
}

TEST(SymExec, InterprocOutArg) {
  // setP(&x) at statement level: *p = 42 propagates to x.
  auto res = parseFixture("kgm_012.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "outArg");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "outArg");
  auto table = buildInterproc(res.tu);

  ExecutorOptions opts;
  opts.interproc = &table;
  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget, opts);
  ASSERT_EQ(r.paths.size(), 1u);
  auto x = r.paths[0].vars.find("x");
  ASSERT_TRUE(x != r.paths[0].vars.end());
  EXPECT_TRUE(x->second.isConst());
  EXPECT_EQ(x->second.constVal, 42);
  auto ret = r.paths[0].vars.find("return");
  ASSERT_TRUE(ret != r.paths[0].vars.end());
  EXPECT_EQ(ret->second.constVal, 42);
}

TEST(SymExec, InterprocCycleGuard) {
  // cycleA → cycleB → cycleA must not recurse forever: the nested call
  // stays symbolic.
  auto res = parseFixture("kgm_012.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "cycleA");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "cycleA");
  auto table = buildInterproc(res.tu);

  ExecutorOptions opts;
  opts.interproc = &table;
  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget, opts);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("return");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  // cycleA's return = cycleB's summary; inside it, the nested cycleA
  // call stays symbolic (single level, no infinite recursion).
  EXPECT_EQ(it->second.expr, "(cycleA a)");
}

TEST(SymExec, InterprocDisabledFallsBack) {
  // No interproc table → "(plus a)" opaque (pre-T-17 behaviour).
  auto res = parseFixture("kgm_012.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "useRet");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "useRet");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  auto it = r.paths[0].vars.find("return");
  ASSERT_TRUE(it != r.paths[0].vars.end());
  EXPECT_FALSE(it->second.isConst());
  EXPECT_EQ(it->second.expr, "(plus a)");
}

// ---------------------------------------------------------------------------
// T-19: range propagation through the engine (kgm_013.c)
// ---------------------------------------------------------------------------

TEST(SymExec, RangePropagatesThroughConsts) {
  auto res = parseFixture("kgm_008.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "straightConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "straightConst");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  // d = c + 2 with c = 40 → range [42, 42].
  auto d = r.finalState.find("d");
  ASSERT_TRUE(d != r.finalState.end());
  ASSERT_TRUE(d->second.range.has_value());
  EXPECT_EQ(*d->second.range, midend::rangeOf(42));
  auto c = r.finalState.find("c");
  ASSERT_TRUE(c != r.finalState.end());
  ASSERT_TRUE(c->second.range.has_value());
  EXPECT_EQ(*c->second.range, midend::rangeOf(40));
}

TEST(SymExec, IncDecConstWithRange) {
  auto res = parseFixture("kgm_013.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "incConst");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "incConst");

  AnalysisBudget budget;
  ExecResult r = executeFunction(*cfg, *fn, budget);
  ASSERT_EQ(r.paths.size(), 1u);
  // c = 41; c++ → 42; d = c-- → d = 42, c = 41.
  auto c = r.paths[0].vars.find("c");
  ASSERT_TRUE(c != r.paths[0].vars.end());
  EXPECT_TRUE(c->second.isConst());
  EXPECT_EQ(c->second.constVal, 41);
  auto d = r.paths[0].vars.find("d");
  ASSERT_TRUE(d != r.paths[0].vars.end());
  EXPECT_TRUE(d->second.isConst());
  EXPECT_EQ(d->second.constVal, 42);
  ASSERT_TRUE(d->second.range.has_value());
  EXPECT_EQ(*d->second.range, midend::rangeOf(42));
}
