#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami;

namespace {

frontend::ParseResult parseSample(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/" + name);
}

bool hasName(const std::vector<ir::Node*>& nodes, const std::string& name) {
  for (const ir::Node* n : nodes) {
    if (n->name == name)
      return true;
  }
  return false;
}

} // namespace

TEST(Frontend, ParsesCBasic) {
  auto res = parseSample("c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_EQ(res.tu.lang, "c");
  ASSERT_TRUE(res.tu.root);
  EXPECT_EQ(res.tu.root->kind, ir::Node::Kind::TranslationUnit);

  auto fns = ir::collectFunctions(res.tu);
  EXPECT_TRUE(hasName(fns, "add"));
  EXPECT_TRUE(hasName(fns, "fact"));
  EXPECT_TRUE(hasName(fns, "classify"));
  EXPECT_TRUE(hasName(fns, "main"));
  EXPECT_EQ(res.tu.diagnostics.size(), 0u);
}

TEST(Frontend, ParsesCpp17) {
  auto res = parseSample("cpp17.cpp");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_EQ(res.tu.lang, "c++");

  auto* ns = ir::findDecl(res.tu, "geo");
  ASSERT_TRUE(ns) << "namespace geo not found";
  EXPECT_EQ(ns->kind, ir::Node::Kind::Namespace);

  auto* point = ir::findDecl(res.tu, "Point");
  ASSERT_TRUE(point) << "struct Point not found";
  EXPECT_EQ(point->kind, ir::Node::Kind::Record);
  int fields = 0;
  for (const ir::Node* k : point->kids) {
    if (k->kind == ir::Node::Kind::Field)
      ++fields;
  }
  EXPECT_EQ(fields, 2);

  auto* circle = ir::findDecl(res.tu, "Circle");
  ASSERT_TRUE(circle);
  EXPECT_EQ(circle->kind, ir::Node::Kind::Record);
}

TEST(Frontend, BrokenCodeKeepsGoing) {
  auto res = parseSample("broken.c");
  ASSERT_TRUE(res.ok) << res.error;
  ASSERT_TRUE(res.tu.root);
  EXPECT_GE(res.tu.diagnostics.size(), 1u);
  // The intact function must still be lowered despite the errors.
  EXPECT_TRUE(ir::findDecl(res.tu, "fact2") != nullptr);
}