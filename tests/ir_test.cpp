#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami;

namespace {

ir::TranslationUnit parseSample(const std::string& name) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/" + name);
  EXPECT_TRUE(res.ok) << res.error;
  return std::move(res.tu);
}

std::vector<ir::Node*> findAll(ir::Node* root, ir::Node::Kind k) {
  std::vector<ir::Node*> out;
  for (ir::Node* n : ir::walkPreorder(root)) {
    if (n->kind == k)
      out.push_back(n);
  }
  return out;
}

} // namespace

TEST(Ir, AddSignature) {
  auto tu = parseSample("c_basic.c");
  auto* add = ir::findDecl(tu, "add");
  ASSERT_TRUE(add);
  ASSERT_EQ(add->kind, ir::Node::Kind::Function);
  ASSERT_TRUE(add->type);
  EXPECT_EQ(add->type->kind, ir::Type::Kind::Function);
  ASSERT_TRUE(add->type->returnType);
  EXPECT_EQ(add->type->returnType->kind, ir::Type::Kind::Int);
  ASSERT_EQ(add->type->paramTypes.size(), 2u);
  EXPECT_EQ(add->type->paramTypes[0]->kind, ir::Type::Kind::Int);
  EXPECT_EQ(add->type->paramTypes[1]->kind, ir::Type::Kind::Int);

  int parms = 0;
  for (const ir::Node* k : add->kids) {
    if (k->kind == ir::Node::Kind::ParmVar)
      ++parms;
  }
  EXPECT_EQ(parms, 2);
}

TEST(Ir, BinaryPlusInAdd) {
  auto tu = parseSample("c_basic.c");
  auto* add = ir::findDecl(tu, "add");
  ASSERT_TRUE(add);
  auto bins = findAll(add, ir::Node::Kind::Binary);
  bool found = false;
  for (const ir::Node* b : bins) {
    if (b->opSpelling == "+")
      found = true;
  }
  EXPECT_TRUE(found) << "Binary '+' not found in add()";
}

TEST(Ir, DeclRefResolves) {
  auto tu = parseSample("c_basic.c");
  auto* add = ir::findDecl(tu, "add");
  ASSERT_TRUE(add);
  auto refs = findAll(add, ir::Node::Kind::DeclRef);
  ASSERT_FALSE(refs.empty());
  for (const ir::Node* r : refs) {
    ASSERT_GE(r->refId, 0) << "unresolved DeclRef '" << r->name << "'";
    auto* target = tu.arena->node(r->refId);
    ASSERT_TRUE(target);
    EXPECT_EQ(target->kind, ir::Node::Kind::ParmVar);
  }
}

TEST(Ir, ControlFlowKinds) {
  auto tu = parseSample("c_basic.c");
  EXPECT_FALSE(findAll(tu.root, ir::Node::Kind::If).empty());
  EXPECT_FALSE(findAll(tu.root, ir::Node::Kind::While).empty());
  EXPECT_FALSE(findAll(tu.root, ir::Node::Kind::For).empty());
  EXPECT_FALSE(findAll(tu.root, ir::Node::Kind::Switch).empty());
  auto gotos = findAll(tu.root, ir::Node::Kind::Goto);
  ASSERT_FALSE(gotos.empty());
  EXPECT_FALSE(gotos[0]->name.empty()) << "goto label name not resolved";
}

TEST(Ir, IntegerLiteralValue) {
  auto tu = parseSample("c_basic.c");
  auto ints = findAll(tu.root, ir::Node::Kind::IntegerLiteral);
  ASSERT_FALSE(ints.empty());
  bool hasZero = false;
  for (const ir::Node* i : ints) {
    if (i->intValue && *i->intValue == 0)
      hasZero = true;
  }
  EXPECT_TRUE(hasZero);
}

TEST(Ir, EnumConstantValues) {
  auto tu = parseSample("cpp17.cpp");
  auto* color = ir::findDecl(tu, "Color");
  ASSERT_TRUE(color) << "enum Color not found";
  EXPECT_EQ(color->kind, ir::Node::Kind::Enum);
  bool hasRed1 = false;
  for (const ir::Node* k : color->kids) {
    if (k->kind == ir::Node::Kind::EnumConstant && k->name == "Red" && k->intValue &&
        *k->intValue == 1) {
      hasRed1 = true;
    }
  }
  EXPECT_TRUE(hasRed1);
}

TEST(Ir, DumpTextAndJson) {
  auto tu = parseSample("c_basic.c");
  auto text = ir::dumpText(tu);
  EXPECT_NE(text.find("Function add("), std::string::npos);
  EXPECT_NE(text.find("WhileStmt"), std::string::npos);
  EXPECT_NE(text.find("GotoStmt"), std::string::npos);

  auto json = ir::dumpJson(tu);
  EXPECT_EQ(json.front(), '{');
  EXPECT_NE(json.find("\"kind\":\"TranslationUnit\""), std::string::npos);
}

TEST(Ir, BrokenHasDiagnostics) {
  auto tu = parseSample("broken.c");
  EXPECT_GE(tu.diagnostics.size(), 1u);
}