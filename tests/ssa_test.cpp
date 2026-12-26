// tests/ssa_test.cpp — SSA v0 (T-10).
//
// Spec trace: docs/spec/02-architecture.md §3.4; impl 0003 T-10.
// Fixture kgm_006.c: diamond (join phi) + while loop (back edge,
// loop-carried phi).

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"
#include "midend/ssa.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

using namespace kagami;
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

int blockWithLabel(const Cfg& cfg, const std::string& label) {
  for (size_t i = 0; i < cfg.blocks.size(); ++i) {
    if (cfg.blocks[i].label == label)
      return static_cast<int>(i);
  }
  return -1;
}

bool hasPhi(const SsaResult& r, unsigned block, const std::string& symbol) {
  for (const SsaPhi& p : r.phis[block]) {
    if (p.symbol == symbol)
      return true;
  }
  return false;
}

frontend::ParseResult parseFixture(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

} // namespace

TEST(DataflowSSA, DiamondPhiAtJoin) {
  auto res = parseFixture("kgm_006.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "diamond");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "diamond");
  SsaResult ssa = buildSsa(*cfg, *fn);

  const int after = blockWithLabel(*cfg, "after-if");
  const int thenB = blockWithLabel(*cfg, "then");
  const int elseB = blockWithLabel(*cfg, "else");
  ASSERT_GE(after, 0);
  ASSERT_GE(thenB, 0);
  ASSERT_GE(elseB, 0);

  // r is defined in both arms → phi at the join.
  EXPECT_TRUE(hasPhi(ssa, after, "r"));
  // ... and nowhere else.
  EXPECT_TRUE(ssa.phis[thenB].empty());
  EXPECT_TRUE(ssa.phis[elseB].empty());
  EXPECT_TRUE(ssa.phis[0].empty()); // entry
}

TEST(DataflowSSA, LoopHeaderAndCarriedPhis) {
  auto res = parseFixture("kgm_006.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "loopfn");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "loopfn");
  SsaResult ssa = buildSsa(*cfg, *fn);

  // Exactly one natural loop; header is the while.cond block.
  ASSERT_EQ(ssa.loopHeaders.size(), 1u);
  const int cond = blockWithLabel(*cfg, "while.cond");
  ASSERT_GE(cond, 0);
  EXPECT_EQ(ssa.loopHeaders[0], static_cast<unsigned>(cond));

  // s and n are loop-carried → phi at the header (sorted: n, s).
  ASSERT_TRUE(hasPhi(ssa, cond, "s"));
  ASSERT_TRUE(hasPhi(ssa, cond, "n"));
  const auto& phis = ssa.phis[cond];
  ASSERT_EQ(phis.size(), 2u);
  EXPECT_EQ(phis[0].symbol, "n");
  EXPECT_EQ(phis[1].symbol, "s");
}

TEST(DataflowSSA, DominatorTree) {
  auto res = parseFixture("kgm_006.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "diamond");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "diamond");
  SsaResult ssa = buildSsa(*cfg, *fn);

  ASSERT_EQ(ssa.idom.size(), cfg->blocks.size());
  EXPECT_EQ(ssa.idom[0], -1); // entry: root
  // The if lives in the entry block → then/else/after-if all dominated
  // by entry directly.
  const int thenB = blockWithLabel(*cfg, "then");
  const int elseB = blockWithLabel(*cfg, "else");
  const int after = blockWithLabel(*cfg, "after-if");
  EXPECT_EQ(ssa.idom[thenB], 0);
  EXPECT_EQ(ssa.idom[elseB], 0);
  EXPECT_EQ(ssa.idom[after], 0);
}

TEST(DataflowSSA, NoLoopsInDiamond) {
  auto res = parseFixture("kgm_006.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "diamond");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "diamond");
  SsaResult ssa = buildSsa(*cfg, *fn);
  EXPECT_TRUE(ssa.loopHeaders.empty());
}

TEST(DataflowSSA, ErrorPathsAndDeterminism) {
  auto res = parseFixture("kgm_006.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "diamond");
  ASSERT_TRUE(fn);

  // Empty CFG → empty everything, no crash.
  Cfg bare;
  SsaResult rb = buildSsa(bare, *fn);
  EXPECT_TRUE(rb.phis.empty());
  EXPECT_TRUE(rb.idom.empty());
  EXPECT_TRUE(rb.loopHeaders.empty());

  // Determinism: two builds → identical results.
  auto cfg = cfgOf(res.tu, "loopfn");
  ASSERT_TRUE(cfg);
  SsaResult s1 = buildSsa(*cfg, *fn);
  SsaResult s2 = buildSsa(*cfg, *fn);
  EXPECT_EQ(s1.idom, s2.idom);
  EXPECT_EQ(s1.loopHeaders, s2.loopHeaders);
  ASSERT_EQ(s1.phis.size(), s2.phis.size());
  for (size_t b = 0; b < s1.phis.size(); ++b) {
    ASSERT_EQ(s1.phis[b].size(), s2.phis[b].size());
    for (size_t i = 0; i < s1.phis[b].size(); ++i) {
      EXPECT_EQ(s1.phis[b][i].symbol, s2.phis[b][i].symbol);
    }
  }
}
