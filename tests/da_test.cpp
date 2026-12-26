// tests/da_test.cpp — definite assignment v0 (T-11).
//
// Spec trace: docs/spec/02-architecture.md §3.4; impl 0003 T-11.
// Fixture kgm_007.c: allPaths / maybeUninit / condUninit.

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"
#include "midend/da.h"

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

bool hasUninitRead(const DAResult& r, const std::string& symbol) {
  for (const UninitRead& u : r.uninitReads) {
    if (u.symbol == symbol)
      return true;
  }
  return false;
}

frontend::ParseResult parseFixture(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

} // namespace

TEST(DataflowDA, AllPathsAssignedNoUninit) {
  auto res = parseFixture("kgm_007.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "allPaths");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "allPaths");

  DAResult da = buildDefiniteAssignment(*cfg, *fn);
  // r assigned in both arms → the join has r → no uninit read.
  EXPECT_FALSE(hasUninitRead(da, "r"));
  EXPECT_TRUE(da.uninitReads.empty());
  // n is a param → assigned at entry.
  EXPECT_TRUE(da.assignedOnEntry[0].count("n"));
}

TEST(DataflowDA, NeverAssignedIsUninit) {
  auto res = parseFixture("kgm_007.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "maybeUninit");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "maybeUninit");

  DAResult da = buildDefiniteAssignment(*cfg, *fn);
  ASSERT_TRUE(hasUninitRead(da, "r"));
  // The read node carries a location.
  for (const UninitRead& u : da.uninitReads) {
    EXPECT_EQ(u.symbol, "r");
    ASSERT_TRUE(u.node);
    EXPECT_GT(u.node->loc.line, 0u);
  }
}

TEST(DataflowDA, CondAssignedIsUninit) {
  auto res = parseFixture("kgm_007.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "condUninit");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "condUninit");

  DAResult da = buildDefiniteAssignment(*cfg, *fn);
  // r assigned only in the then arm → join intersects to {} → uninit read.
  EXPECT_TRUE(hasUninitRead(da, "r"));
}

TEST(DataflowDA, ParamsCountAsAssigned) {
  // c_basic fact: n is a param used in the loop condition — never uninit.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto cfg = cfgOf(res.tu, "fact");
  ASSERT_TRUE(cfg);
  ir::Node* fn = findFn(res.tu, "fact");

  DAResult da = buildDefiniteAssignment(*cfg, *fn);
  EXPECT_FALSE(hasUninitRead(da, "n")); // param
  EXPECT_FALSE(hasUninitRead(da, "r")); // int r = 1; initialized
  EXPECT_TRUE(da.assignedOnEntry[0].count("n"));
}

TEST(DataflowDA, ErrorPathsAndDeterminism) {
  auto res = parseFixture("kgm_007.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "condUninit");
  ASSERT_TRUE(fn);

  // Empty CFG → empty result.
  Cfg bare;
  DAResult rb = buildDefiniteAssignment(bare, *fn);
  EXPECT_TRUE(rb.assignedOnEntry.empty());
  EXPECT_TRUE(rb.uninitReads.empty());

  // Non-Function input → empty.
  auto cfg = cfgOf(res.tu, "condUninit");
  ASSERT_TRUE(cfg);
  const ir::Node* body = nullptr;
  for (ir::Node* k : fn->kids) {
    if (k && k->kind == ir::Node::Kind::Compound)
      body = k;
  }
  ASSERT_TRUE(body);
  DAResult rn = buildDefiniteAssignment(*cfg, *body);
  EXPECT_TRUE(rn.assignedOnEntry.empty());
  EXPECT_TRUE(rn.uninitReads.empty());

  // Determinism.
  DAResult d1 = buildDefiniteAssignment(*cfg, *fn);
  DAResult d2 = buildDefiniteAssignment(*cfg, *fn);
  ASSERT_EQ(d1.assignedOnEntry.size(), d2.assignedOnEntry.size());
  for (size_t b = 0; b < d1.assignedOnEntry.size(); ++b)
    EXPECT_EQ(d1.assignedOnEntry[b], d2.assignedOnEntry[b]);
  ASSERT_EQ(d1.uninitReads.size(), d2.uninitReads.size());
  for (size_t i = 0; i < d1.uninitReads.size(); ++i) {
    EXPECT_EQ(d1.uninitReads[i].symbol, d2.uninitReads[i].symbol);
    EXPECT_EQ(d1.uninitReads[i].node, d2.uninitReads[i].node);
    EXPECT_EQ(d1.uninitReads[i].block, d2.uninitReads[i].block);
  }
}
