// tests/reach_test.cpp — block reachability (T-09).
//
// Spec trace: docs/spec/02-architecture.md §3.3/§3.4; impl 0003 T-09.

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"
#include "midend/reach.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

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

} // namespace

TEST(DataflowReach, AliveAllReachable) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_005.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto cfg = cfgOf(res.tu, "alive");
  ASSERT_TRUE(cfg);
  ASSERT_FALSE(cfg->blocks.empty());
  ReachResult r = buildReachability(*cfg);
  EXPECT_EQ(r.reachable.size(), cfg->blocks.size());
  EXPECT_TRUE(r.reachable[0]);        // entry
  EXPECT_TRUE(r.unreachable.empty()); // if/else: every block reachable
}

TEST(DataflowReach, DeadCodeAfterReturn) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_005.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto cfg = cfgOf(res.tu, "dead");
  ASSERT_TRUE(cfg);
  ReachResult r = buildReachability(*cfg);

  // Statements after `return 1;` have no incoming edge → unreachable.
  ASSERT_FALSE(r.unreachable.empty());
  bool sawDeadStmt = false;
  for (unsigned b : r.unreachable) {
    for (ir::Node* s : cfg->blocks[b].stmts) {
      if (s && s->kind == ir::Node::Kind::DeclStmt)
        sawDeadStmt = true; // the `int x = 2;` after return
    }
  }
  EXPECT_TRUE(sawDeadStmt);

  // The return block itself is reachable.
  bool sawReturn = false;
  for (size_t b = 0; b < cfg->blocks.size(); ++b) {
    if (!r.reachable[b])
      continue;
    for (ir::Node* s : cfg->blocks[b].stmts) {
      if (s && s->kind == ir::Node::Kind::Return)
        sawReturn = true;
    }
  }
  EXPECT_TRUE(sawReturn);
}

TEST(DataflowReach, GotoBackEdgeAndForward) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_005.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto cfg = cfgOf(res.tu, "gotoMain");
  ASSERT_TRUE(cfg);
  ReachResult r = buildReachability(*cfg);
  // goto loop (back edge) + goto done: everything reachable.
  EXPECT_TRUE(r.unreachable.empty());
  EXPECT_TRUE(r.reachable[0]);
}

TEST(DataflowReach, CBasicMainAllReachable) {
  // The kitchen sink: while/for/switch/goto/label/if-else chain.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto cfg = cfgOf(res.tu, "main");
  ASSERT_TRUE(cfg);
  ReachResult r = buildReachability(*cfg);
  EXPECT_TRUE(r.unreachable.empty());
  for (bool b : r.reachable)
    EXPECT_TRUE(b);
}

TEST(DataflowReach, ErrorPathsAndDeterminism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_005.c");
  ASSERT_TRUE(res.ok) << res.error;

  // Body-less prototype (kgm_003.c fact): single closed block, reachable.
  frontend::ClangFrontend fe2;
  auto res2 = fe2.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_003.c");
  ASSERT_TRUE(res2.ok) << res2.error;
  ir::Node* proto = nullptr;
  for (ir::Node* fn : ir::collectFunctions(res2.tu)) {
    if (fn->name == "fact")
      proto = fn;
  }
  ASSERT_TRUE(proto);
  auto empty = buildCfg(proto);
  ASSERT_TRUE(empty);
  ReachResult re = buildReachability(*empty);
  ASSERT_EQ(re.reachable.size(), 1u);
  EXPECT_TRUE(re.reachable[0]);
  EXPECT_TRUE(re.unreachable.empty());

  // Empty CFG (no blocks) → empty result, no crash.
  Cfg bare;
  ReachResult rb = buildReachability(bare);
  EXPECT_TRUE(rb.reachable.empty());
  EXPECT_TRUE(rb.unreachable.empty());

  // Determinism: same CFG twice → identical results.
  auto cfg = cfgOf(res.tu, "dead");
  ASSERT_TRUE(cfg);
  ReachResult r1 = buildReachability(*cfg);
  ReachResult r2 = buildReachability(*cfg);
  EXPECT_EQ(r1.reachable, r2.reachable);
  EXPECT_EQ(r1.unreachable, r2.unreachable);
}
