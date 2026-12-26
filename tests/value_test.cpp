// tests/value_test.cpp — lvalue/rvalue model (T-06).
//
// Spec trace: docs/spec/02-architecture.md §3.2; impl 0003 T-06.
// Table-driven: one expression shape per fixture function.

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/value.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::midend;

namespace {

frontend::ParseResult parseFixture(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

ir::Node* findFn(ir::TranslationUnit& tu, const std::string& name) {
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == name)
      return fn;
  }
  return nullptr;
}

/// First Return expression operand of a function (fixture convention:
/// each fixture function returns the expression under test directly).
const ir::Node* returnExpr(const ir::Node& fn) {
  for (ir::Node* k : fn.kids) {
    if (!k || k->kind != ir::Node::Kind::Compound)
      continue;
    for (ir::Node* s : k->kids) {
      if (s && s->kind == ir::Node::Kind::Return && !s->kids.empty())
        return s->kids.front();
    }
  }
  return nullptr;
}

} // namespace

TEST(SymtabLValue, TableDrivenExtraction) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;

  struct Row {
    const char* fn;
    Value::Kind kind;
    const char* rendered;
  };
  const std::vector<Row> rows = {
      {"litfn", Value::Kind::Literal, "42"},         {"symfn", Value::Kind::Symbol, "a"},
      {"binop", Value::Kind::Op, "(a + b)"},         {"unop", Value::Kind::Op, "(- a)"},
      {"castfn", Value::Kind::Cast, "((double) a)"}, {"derefff", Value::Kind::Op, "(* p)"},
      {"indexfn", Value::Kind::Index, "(p[i])"},     {"memberfn", Value::Kind::Member, "(s->x)"},
      {"assignfn", Value::Kind::Op, "((* p) = v)"},
  };
  for (const Row& r : rows) {
    ir::Node* fn = findFn(res.tu, r.fn);
    ASSERT_TRUE(fn) << r.fn;
    const ir::Node* expr = returnExpr(*fn);
    ASSERT_TRUE(expr) << r.fn << " has no return expr";
    Value v = extractValue(*expr);
    EXPECT_EQ(v.kind, r.kind) << r.fn;
    EXPECT_EQ(valueToString(v), r.rendered) << r.fn;
  }
}

TEST(SymtabLValue, BinaryStructure) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "binop");
  ASSERT_TRUE(fn);
  Value v = extractValue(*returnExpr(*fn));
  ASSERT_EQ(v.kind, Value::Kind::Op);
  EXPECT_EQ(v.text, "+");
  ASSERT_EQ(v.ops.size(), 2u);
  EXPECT_EQ(v.ops[0].kind, Value::Kind::Symbol);
  EXPECT_EQ(v.ops[0].text, "a");
  EXPECT_EQ(v.ops[1].kind, Value::Kind::Symbol);
  EXPECT_EQ(v.ops[1].text, "b");
}

TEST(SymtabLValue, NestedAssignDeref) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "assignfn");
  ASSERT_TRUE(fn);
  Value v = extractValue(*returnExpr(*fn));
  ASSERT_EQ(v.kind, Value::Kind::Op);
  EXPECT_EQ(v.text, "=");
  ASSERT_EQ(v.ops.size(), 2u);
  // LHS: (*p) — unary deref of symbol p.
  EXPECT_EQ(v.ops[0].kind, Value::Kind::Op);
  EXPECT_EQ(v.ops[0].text, "*");
  ASSERT_EQ(v.ops[0].ops.size(), 1u);
  EXPECT_EQ(v.ops[0].ops[0].kind, Value::Kind::Symbol);
  EXPECT_EQ(v.ops[0].ops[0].text, "p");
  // RHS: v.
  EXPECT_EQ(v.ops[1].kind, Value::Kind::Symbol);
  EXPECT_EQ(v.ops[1].text, "v");
}

TEST(SymtabLValue, MemberAndIndexOperands) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;

  ir::Node* mem = findFn(res.tu, "memberfn");
  ASSERT_TRUE(mem);
  Value mv = extractValue(*returnExpr(*mem));
  ASSERT_EQ(mv.kind, Value::Kind::Member);
  EXPECT_EQ(mv.text, "x");
  ASSERT_EQ(mv.ops.size(), 1u);
  EXPECT_EQ(mv.ops[0].kind, Value::Kind::Symbol);
  EXPECT_EQ(mv.ops[0].text, "s");

  ir::Node* idx = findFn(res.tu, "indexfn");
  ASSERT_TRUE(idx);
  Value iv = extractValue(*returnExpr(*idx));
  ASSERT_EQ(iv.kind, Value::Kind::Index);
  ASSERT_EQ(iv.ops.size(), 2u);
  EXPECT_EQ(iv.ops[0].text, "p");
  EXPECT_EQ(iv.ops[1].text, "i");
}

TEST(SymtabLValue, SymbolCarriesRefTarget) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fn = findFn(res.tu, "symfn");
  ASSERT_TRUE(fn);
  Value v = extractValue(*returnExpr(*fn));
  ASSERT_EQ(v.kind, Value::Kind::Symbol);
  EXPECT_EQ(v.text, "a");
  EXPECT_GE(v.refTarget, 0); // DeclRef resolved to the ParmVar node
}

TEST(SymtabLValue, UnknownAndDeterminism) {
  auto res = parseFixture("kgm_004.c");
  ASSERT_TRUE(res.ok) << res.error;

  // A Compound statement node is not an expression → Unknown.
  ir::Node* fn = findFn(res.tu, "binop");
  ASSERT_TRUE(fn);
  const ir::Node* compound = nullptr;
  for (ir::Node* k : fn->kids) {
    if (k && k->kind == ir::Node::Kind::Compound)
      compound = k;
  }
  ASSERT_TRUE(compound);
  Value unknown = extractValue(*compound);
  EXPECT_EQ(unknown.kind, Value::Kind::Unknown);
  EXPECT_EQ(valueToString(unknown), "?");

  // Determinism: same node extracted twice → identical rendering.
  Value v1 = extractValue(*returnExpr(*fn));
  Value v2 = extractValue(*returnExpr(*fn));
  EXPECT_EQ(valueToString(v1), valueToString(v2));
  EXPECT_EQ(kindName(v1.kind), "op");
  EXPECT_EQ(kindName(Value::Kind::Unknown), "unknown");
}
