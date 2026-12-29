#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include "portable.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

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

// T-74 (R04): declaration identity and canonical type, the keys of later
// analysis state.
TEST(Ir, ShadowedNamesHaveDistinctDeclIds) {
  const std::string file =
      (std::filesystem::temp_directory_path() /
       ("kagami_ir_" + std::to_string(kagami::testing_support::processId()) + ".c"))
          .generic_string();
  std::ofstream(file, std::ios::binary)
      << "int g; void h(int);\n"
         "typedef unsigned short U16; enum E { A = -1 };\n"
         "int f(int x){ U16 u = 0; enum E e = A; int* p = &g; h(x); { int x = 2; h(x); }"
         " h(x); h(g); return u + (int)e + *p; }\n"
         "void h(int v){}\n";
  frontend::ClangFrontend fe;
  auto res = fe.parse(file);
  std::filesystem::remove(file);
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* f = ir::findDecl(res.tu, "f");
  ASSERT_TRUE(f);

  std::vector<const ir::Node*> decls, refs;
  for (const ir::Node* n : ir::walkPreorder(f)) {
    if ((n->kind == ir::Node::Kind::ParmVar || n->kind == ir::Node::Kind::Var) && n->name == "x")
      decls.push_back(n);
    if (n->kind == ir::Node::Kind::DeclRef && n->name == "x")
      refs.push_back(n);
  }
  ASSERT_EQ(decls.size(), 2u);
  ASSERT_EQ(refs.size(), 3u);
  EXPECT_NE(decls[0]->declId, decls[1]->declId);
  EXPECT_EQ(refs[0]->declId, decls[0]->declId);
  EXPECT_EQ(refs[1]->declId, decls[1]->declId);
  EXPECT_EQ(refs[2]->declId, decls[0]->declId);
  EXPECT_EQ(refs[1]->refId, decls[1]->id);

  // A forward reference resolves to the definition; redeclarations share ids.
  for (const ir::Node* n : ir::walkPreorder(f)) {
    if (n->kind == ir::Node::Kind::DeclRef && n->name == "h") {
      const ir::Node* target = res.tu.arena->node(n->refId);
      ASSERT_TRUE(target);
      EXPECT_EQ(target->declId, n->declId);
      EXPECT_FALSE(target->kids.empty());
    }
  }

  const auto type = [&](const char* name) { return ir::findDecl(res.tu, name)->type; };
  EXPECT_EQ(type("u")->canonicalKind, ir::Type::Kind::UShort);
  EXPECT_EQ(type("u")->bitWidth, 16u);
  EXPECT_FALSE(type("u")->isSigned);
  EXPECT_FALSE(type("u")->isPointer);
  EXPECT_EQ(type("e")->canonicalKind, ir::Type::Kind::Enum);
  EXPECT_EQ(type("e")->bitWidth, 32u);
  EXPECT_TRUE(type("e")->isSigned);
  EXPECT_TRUE(type("p")->isPointer);
  EXPECT_EQ(type("p")->bitWidth, 64u);
  EXPECT_FALSE(type("p")->isSigned);
  EXPECT_TRUE(type("g")->isSigned);
}
