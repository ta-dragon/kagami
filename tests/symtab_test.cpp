// tests/symtab_test.cpp — symbol table v0 (T-05).
//
// Spec trace: docs/spec/02-architecture.md §3.2; impl 0003 T-05.

#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/symtab.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::midend;

namespace {

frontend::ParseResult parseSample(const std::string& dir, const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(dir + "/" + name);
}

ir::Node* findFn(ir::TranslationUnit& tu, const std::string& name) {
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == name)
      return fn;
  }
  return nullptr;
}

} // namespace

TEST(Symtab, BasicFactAndAdd) {
  auto res = parseSample(std::string(KAGAMI_SAMPLES_DIR), "c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  // fact(int n) { int r = 1; ... } → param n, local r.
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);
  SymbolTable ft = SymbolTable::build(*fact);
  ASSERT_EQ(ft.symbols().size(), 2u);
  EXPECT_EQ(ft.symbols()[0].name, "n");
  EXPECT_EQ(storageToString(ft.symbols()[0].storage), "param");
  EXPECT_EQ(ir::typeToString(ft.symbols()[0].type), "int");
  EXPECT_TRUE(ft.symbols()[0].decl.valid());
  EXPECT_EQ(ft.symbols()[1].name, "r");
  EXPECT_EQ(storageToString(ft.symbols()[1].storage), "local");
  EXPECT_EQ(ir::typeToString(ft.symbols()[1].type), "int");
  EXPECT_EQ(ft.find("n")->storage, Storage::Param);
  EXPECT_EQ(ft.find("r")->storage, Storage::Local);

  // add(int a, int b) → two params, no locals.
  ir::Node* add = findFn(res.tu, "add");
  ASSERT_TRUE(add);
  SymbolTable at = SymbolTable::build(*add);
  ASSERT_EQ(at.symbols().size(), 2u);
  EXPECT_EQ(at.symbols()[0].name, "a");
  EXPECT_EQ(at.symbols()[1].name, "b");
  EXPECT_EQ(at.symbols()[0].storage, Storage::Param);
  EXPECT_EQ(at.symbols()[1].storage, Storage::Param);
  EXPECT_EQ(ir::typeToString(at.symbols()[1].type), "int");
}

TEST(Symtab, MainHasLocalsNoParams) {
  auto res = parseSample(std::string(KAGAMI_SAMPLES_DIR), "c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  ir::Node* main = findFn(res.tu, "main");
  ASSERT_TRUE(main);
  SymbolTable t = SymbolTable::build(*main);
  // main(void): v, p, sz, t, i — all locals, no params.
  ASSERT_EQ(t.symbols().size(), 5u);
  const std::vector<std::string> want = {"v", "p", "sz", "t", "i"};
  for (size_t i = 0; i < want.size(); ++i) {
    EXPECT_EQ(t.symbols()[i].name, want[i]);
    EXPECT_EQ(t.symbols()[i].storage, Storage::Local);
  }
  EXPECT_EQ(ir::typeToString(t.find("v")->type), "int[4]");
  EXPECT_EQ(ir::typeToString(t.find("p")->type), "int *");
}

TEST(Symtab, ShadowingFirstWins) {
  auto res = parseSample(std::string(KAGAMI_P1_FIXTURES_DIR), "kgm_003.c");
  ASSERT_TRUE(res.ok) << res.error;

  ir::Node* sh = findFn(res.tu, "shadowing");
  ASSERT_TRUE(sh);
  SymbolTable t = SymbolTable::build(*sh);
  // Outer v wins; the inner block's shadowing v is not a second entry.
  ASSERT_EQ(t.symbols().size(), 1u);
  EXPECT_EQ(t.symbols()[0].name, "v");
  EXPECT_EQ(t.find("v")->storage, Storage::Local);
  EXPECT_EQ(t.find("v")->decl.line, 14u); // outer declaration line
}

TEST(Symtab, PrototypeNoBody) {
  auto res = parseSample(std::string(KAGAMI_P1_FIXTURES_DIR), "kgm_003.c");
  ASSERT_TRUE(res.ok) << res.error;

  ir::Node* proto = findFn(res.tu, "fact");
  ASSERT_TRUE(proto);
  ASSERT_EQ(proto->kind, ir::Node::Kind::Function);
  SymbolTable t = SymbolTable::build(*proto);
  // Prototype: params only, no body → no locals, no crash.
  ASSERT_EQ(t.symbols().size(), 1u);
  EXPECT_EQ(t.symbols()[0].name, "n");
  EXPECT_EQ(t.symbols()[0].storage, Storage::Param);
}

TEST(Symtab, NotAFunctionYieldsEmpty) {
  auto res = parseSample(std::string(KAGAMI_P1_FIXTURES_DIR), "kgm_002.c");
  ASSERT_TRUE(res.ok) << res.error;

  // A Record node is not a Function → empty table.
  ir::Node* rec = ir::findDecl(res.tu, "Point");
  ASSERT_TRUE(rec);
  ASSERT_NE(rec->kind, ir::Node::Kind::Function);
  SymbolTable t = SymbolTable::build(*rec);
  EXPECT_TRUE(t.symbols().empty());
  EXPECT_EQ(t.find("x"), nullptr);
}

TEST(Symtab, FindMissesAndDeterminism) {
  auto res = parseSample(std::string(KAGAMI_SAMPLES_DIR), "c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  ir::Node* fact = findFn(res.tu, "fact");
  ASSERT_TRUE(fact);

  SymbolTable t = SymbolTable::build(*fact);
  EXPECT_EQ(t.find("n"), t.find("n")); // same pointer
  EXPECT_EQ(t.find("missing"), nullptr);
  EXPECT_EQ(t.find(""), nullptr);

  // Two builds → identical symbol sets (order + names + types).
  SymbolTable t2 = SymbolTable::build(*fact);
  ASSERT_EQ(t.symbols().size(), t2.symbols().size());
  for (size_t i = 0; i < t.symbols().size(); ++i) {
    EXPECT_EQ(t.symbols()[i].name, t2.symbols()[i].name);
    EXPECT_EQ(t.symbols()[i].storage, t2.symbols()[i].storage);
    EXPECT_EQ(ir::typeToString(t.symbols()[i].type), ir::typeToString(t2.symbols()[i].type));
  }
}
