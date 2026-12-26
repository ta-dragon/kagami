// tests/defuse_test.cpp — def-use chains v0 (T-08).
//
// Spec trace: docs/spec/02-architecture.md §3.4; impl 0003 T-08.
// Fixture convention: c_basic.c fact() (lines):
//   10: int fact(int n) {
//   11:   int r = 1;
//   12:   while (n > 1) {
//   13:     r *= n;
//   14:     n = n - 1;
//   15:   }
//   16:   return r;
//   17: }

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/defuse.h"

#include <gtest/gtest.h>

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

struct Row {
  DefUseKind kind;
  unsigned line;
};

void expectChain(const std::vector<DefUsePoint>& chain, const std::vector<Row>& want) {
  ASSERT_EQ(chain.size(), want.size());
  for (size_t i = 0; i < want.size(); ++i) {
    EXPECT_EQ(chain[i].kind, want[i].kind) << "at " << i;
    EXPECT_EQ(chain[i].node->loc.line, want[i].line) << "at " << i;
  }
}

} // namespace

TEST(DataflowDU, FactRChain) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);

  // r: def@11 (int r = 1), def@13 + use@13 (r *= n reads r), use@16.
  auto r = defUseChain(*fact, "r");
  expectChain(
      r,
      {{DefUseKind::Def, 11}, {DefUseKind::Def, 13}, {DefUseKind::Use, 13}, {DefUseKind::Use, 16}});
}

TEST(DataflowDU, FactNChain) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);

  // n (param): use@12 (n > 1), use@13 (r *= n), def@14 + use@14 (n = n-1).
  auto n = defUseChain(*fact, "n");
  expectChain(
      n,
      {{DefUseKind::Use, 12}, {DefUseKind::Use, 13}, {DefUseKind::Def, 14}, {DefUseKind::Use, 14}});
}

TEST(DataflowDU, ParamOnlyFunction) {
  // add(int a, int b) { return a + b; } — uses without defs.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* add = findFn(res.tu, "add");
  ASSERT_TRUE(add);

  auto a = defUseChain(*add, "a");
  expectChain(a, {{DefUseKind::Use, 7}});
  auto b = defUseChain(*add, "b");
  expectChain(b, {{DefUseKind::Use, 7}});
  EXPECT_TRUE(defUseChain(*add, "missing").empty());
}

TEST(DataflowDU, FullChainSymbolCoverage) {
  // buildDefUse covers every symbol referenced in fact(): r and n only.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);

  auto all = buildDefUse(*fact);
  ASSERT_FALSE(all.empty());
  std::vector<std::string> symbols;
  for (const DefUsePoint& p : all) {
    if (p.symbol != "r" && p.symbol != "n")
      FAIL() << "unexpected symbol: " << p.symbol;
    EXPECT_NE(p.node, nullptr);
    bool seen = false;
    for (const std::string& s : symbols) {
      if (s == p.symbol)
        seen = true;
    }
    if (!seen)
      symbols.push_back(p.symbol);
  }
  ASSERT_EQ(symbols.size(), 2u);
  EXPECT_EQ(kindName(DefUseKind::Def), "def");
  EXPECT_EQ(kindName(DefUseKind::Use), "use");
}

TEST(DataflowDU, ErrorPathsAndDeterminism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);

  // Non-Function input → empty.
  ir::Node* notFn = ir::findDecl(res.tu, "add"); // still a Function...
  ASSERT_TRUE(notFn);
  // Use a non-decl child instead: fact's Compound body.
  const ir::Node* body = nullptr;
  for (ir::Node* k : fact->kids) {
    if (k && k->kind == ir::Node::Kind::Compound)
      body = k;
  }
  ASSERT_TRUE(body);
  EXPECT_TRUE(buildDefUse(*body).empty()); // not a Function

  // Prototype (kgm_003.c fact): Function without body → empty.
  frontend::ClangFrontend fe2;
  auto res2 = fe2.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_003.c");
  ASSERT_TRUE(res2.ok) << res2.error;
  for (ir::Node* fn : ir::collectFunctions(res2.tu)) {
    if (fn->name == "fact") {
      EXPECT_TRUE(buildDefUse(*fn).empty());
      break;
    }
  }

  // Determinism: two builds → identical sequences.
  auto c1 = buildDefUse(*fact);
  auto c2 = buildDefUse(*fact);
  ASSERT_EQ(c1.size(), c2.size());
  for (size_t i = 0; i < c1.size(); ++i) {
    EXPECT_EQ(c1[i].kind, c2[i].kind);
    EXPECT_EQ(c1[i].symbol, c2[i].symbol);
    EXPECT_EQ(c1[i].node, c2[i].node);
  }
}
