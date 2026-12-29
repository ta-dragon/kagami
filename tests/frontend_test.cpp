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

// ---------------------------------------------------------------------------
// T-74 (R04): golden IR shape per construct.
// ---------------------------------------------------------------------------

namespace {

ir::TranslationUnit parseSource(const std::string& src, const std::string& ext = "cpp") {
  static int counter = 0;
  const std::filesystem::path file =
      std::filesystem::temp_directory_path() /
      ("kagami_fe_" + std::to_string(kagami::testing_support::processId()) + "_" +
       std::to_string(counter++) + "." + ext);
  std::ofstream(file, std::ios::binary) << src;
  frontend::ClangFrontend fe;
  frontend::ParseOptions po;
  if (ext == "cpp")
    po.clangArgs = {"-std=c++20"};
  auto res = fe.parse(file.generic_string(), po);
  std::filesystem::remove(file);
  EXPECT_TRUE(res.ok) << res.error;
  EXPECT_EQ(res.tu.droppedChildren, 0u) << src;
  return std::move(res.tu);
}

/// `Kind:detail(kids){unevaluated}<refCaptures>=>lambdaFn`; wrappers elided.
std::string shape(const ir::Node* n) {
  n = ir::stripWrappers(n);
  std::string s = n->kindName();
  if (!n->opSpelling.empty())
    s += ":" + n->opSpelling;
  else if (n->kind == ir::Node::Kind::DeclRef || n->kind == ir::Node::Kind::Var ||
           n->kind == ir::Node::Kind::MemberInit)
    s += ":" + n->name;
  if (n->isArrayForm)
    s += "[]";
  if (n->isPlacement)
    s += "!placement";
  const auto list = [&s](const std::vector<ir::Node*>& kids, char open, char close) {
    if (kids.empty())
      return;
    s += open;
    for (size_t i = 0; i < kids.size(); ++i)
      s += (i ? "," : "") + shape(kids[i]);
    s += close;
  };
  list(n->kids, '(', ')');
  list(n->unevaluatedKids, '{', '}');
  list(n->refCaptures, '<', '>');
  if (n->lambdaFn)
    s += "=>" + shape(n->lambdaFn);
  return s;
}

/// Shape of the last statement in function `f`.
std::string lastStmt(const std::string& src, const std::string& ext = "cpp") {
  const auto tu = parseSource(src, ext);
  // System headers also declare things called `f`: take the function with a body.
  const ir::Node* f = nullptr;
  for (const ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == "f" && !fn->kids.empty() && fn->kids.back()->kind == ir::Node::Kind::Compound)
      f = fn;
  }
  if (!f || f->kids.back()->kids.empty())
    return "<no body>";
  return shape(f->kids.back()->kids.back());
}

} // namespace

TEST(FrontendR04, Ternary) {
  EXPECT_EQ(lastStmt("int f(int c){ return c ? 1 : c; }", "c"),
            "ReturnStmt(ConditionalOperator(DeclRefExpr:c,IntegerLiteral,DeclRefExpr:c))");
}

TEST(FrontendR04, NewAndDelete) {
  EXPECT_EQ(lastStmt("int* f(){ return new int(1); }"), "ReturnStmt(NewExpr(IntegerLiteral))");
  EXPECT_EQ(lastStmt("int* f(int n){ return new int[n]; }"),
            "ReturnStmt(NewExpr[](DeclRefExpr:n))");
  EXPECT_EQ(lastStmt("#include <new>\nint* f(void* b){ return new (b) int; }"),
            "ReturnStmt(NewExpr!placement(DeclRefExpr:b))");
  EXPECT_EQ(lastStmt("void f(int* p){ delete p; }"), "DeleteExpr(DeclRefExpr:p)");
  EXPECT_EQ(lastStmt("void f(int* p){ delete[] p; }"), "DeleteExpr[](DeclRefExpr:p)");
}

TEST(FrontendR04, TryCatchThrow) {
  EXPECT_EQ(lastStmt("void f(){ try { throw 1; } catch(int e) { throw; } catch(...) {} }"),
            "TryStmt(CompoundStmt(ThrowExpr(IntegerLiteral)),"
            "CatchStmt(Var:e(ImplicitValueInitExpr),CompoundStmt(ThrowExpr)),"
            "CatchStmt(CompoundStmt))");
}

TEST(FrontendR04, RangeFor) {
  EXPECT_EQ(lastStmt("void f(){ int a[2]={1,2}; for(int v:a) v; }"),
            "ForRangeStmt(Var:v(ImplicitValueInitExpr),DeclRefExpr:a,DeclRefExpr:v)");
}

TEST(FrontendR04, Lambda) {
  EXPECT_EQ(lastStmt("void f(){ int a=1, b=2; auto g=[a,&b](int t){ return t; }; }"),
            "DeclStmt(Var:g(LambdaExpr(DeclRefExpr:a)<DeclRefExpr:b>=>"
            "Function(ParmVar,CompoundStmt(ReturnStmt(DeclRefExpr:t)))))");
  EXPECT_EQ(lastStmt("void f(){ int b=2; auto g=[&]{ b=1; }; }"),
            "DeclStmt(Var:g(LambdaExpr<DeclRefExpr:b>=>"
            "Function(CompoundStmt(BinaryOp:=(DeclRefExpr:b,IntegerLiteral)))))");
  // The body is a function of its own.
  const auto tu = parseSource("void f(){ auto g=[]{}; }");
  EXPECT_EQ(ir::collectFunctions(tu).size(), 2u);
}

TEST(FrontendR04, NullForms) {
  EXPECT_EQ(lastStmt("int* f(){ return nullptr; }"), "ReturnStmt(NullLiteral)");
  for (const char* src :
       {"void f(){ int* p=nullptr; }", "void f(){ int* p=__null; }",
        "void f(){ int* p=((void*)0) ? 0 : (int*)(void*)0; }", "void f(){ int* p=(int*)0; }"}) {
    const auto tu = parseSource(src);
    const ir::Node* p = ir::findDecl(tu, "p");
    ASSERT_TRUE(p && !p->kids.empty()) << src;
    if (std::string(src).find('?') == std::string::npos)
      EXPECT_TRUE(ir::isNullConstant(p->kids.front())) << src;
  }
  const auto tu = parseSource("void f(){ int x=(int)1; int* p=(int*)1; }");
  EXPECT_FALSE(ir::isNullConstant(ir::findDecl(tu, "p")->kids.front()));
}

TEST(FrontendR04, OperatorsIgnoreComments) {
  EXPECT_EQ(lastStmt("int f(int d){ return 1 /*ok*/ / /* a + b */ d; }", "c"),
            "ReturnStmt(BinaryOp:/(IntegerLiteral,DeclRefExpr:d))");
  EXPECT_EQ(lastStmt("void f(int d){ d /*x*/ <<= 1; }", "c"),
            "BinaryOp:<<=(DeclRefExpr:d,IntegerLiteral)");
  EXPECT_EQ(lastStmt("void f(int* d){ ! /*x*/ *d; }", "c"), "UnaryOp:!(UnaryOp:*(DeclRefExpr:d))");
}

TEST(FrontendR04, UnevaluatedOperandsAreOutsideKids) {
  EXPECT_EQ(lastStmt("int f(int d){ return sizeof(1/d); }"),
            "ReturnStmt(SizeOf:sizeof{BinaryOp:/(IntegerLiteral,DeclRefExpr:d)})");
  EXPECT_EQ(lastStmt("bool f(int d){ return noexcept(1/d); }"),
            "ReturnStmt(SizeOf:noexcept{BinaryOp:/(IntegerLiteral,DeclRefExpr:d)})");
  EXPECT_EQ(lastStmt("void f(int d){ decltype(1/d) z = 2; }"),
            "DeclStmt(Var:z(IntegerLiteral){BinaryOp:/(IntegerLiteral,DeclRefExpr:d)})");
  EXPECT_EQ(lastStmt("void f(){ int a[4]; }"), "DeclStmt(Var:a{IntegerLiteral})");
  const auto tu = parseSource("int f(int d){ return sizeof(1/d); }");
  int marked = 0;
  for (const ir::Node* n : ir::walkPreorder(tu.root))
    marked += n->isUnevaluated && n->kind == ir::Node::Kind::DeclRef;
  EXPECT_EQ(marked, 1);
}

TEST(FrontendR04, ConstructorInitializers) {
  const auto tu = parseSource("struct B{ B(int); }; struct A : B { int v; "
                              "A(int a) : B(a), v(a) {} };");
  int inits = 0;
  for (const ir::Node* n : ir::walkPreorder(tu.root))
    inits += n->kind == ir::Node::Kind::MemberInit && n->name == "v";
  EXPECT_EQ(inits, 1);
}

TEST(FrontendR04, UnhandledKindsKeepChildrenAndAreCounted) {
  const auto tu = parseSource("int f(int d){ return ({ d; }); }", "c");
  ASSERT_TRUE(tu.unhandledKinds.count("StmtExpr"));
  EXPECT_EQ(tu.unhandledKinds.at("StmtExpr"), 1u);
  bool seen = false;
  for (const ir::Node* n : ir::walkPreorder(tu.root))
    seen |= n->kind == ir::Node::Kind::DeclRef && n->name == "d";
  EXPECT_TRUE(seen);
}

TEST(FrontendR04, SamplesLowerWithoutDroppedChildren) {
  namespace fs = std::filesystem;
  const fs::path root = KAGAMI_SAMPLES_DIR;
  std::vector<fs::path> files = {root / "cpp17.cpp", root / "c_basic.c"};
  size_t external = 0; // fetched projects present
  for (const char* dir : {"fuzz", "external/cjson", "external/zlib"}) {
    // samples/external is fetched separately and absent in a clean clone.
    if (std::string(dir).rfind("external/", 0) == 0 && !fs::is_directory(root / dir))
      continue;
    ASSERT_TRUE(fs::is_directory(root / dir)) << dir;
    external += std::string(dir).rfind("external/", 0) == 0;
    for (const auto& e : fs::directory_iterator(root / dir)) {
      const std::string ext = e.path().extension().string();
      if (ext == ".c" || ext == ".cpp")
        files.push_back(e.path());
    }
  }
  // In a clean clone only the checked-in sources are there.
  ASSERT_GT(files.size(), external == 2 ? 20u : 2u);
  for (const fs::path& file : files) {
    frontend::ClangFrontend fe;
    frontend::ParseOptions po;
    if (file.extension() == ".cpp")
      po.clangArgs = {"-std=c++17"};
    const auto res = fe.parse(file.generic_string(), po);
    ASSERT_TRUE(res.ok) << file << ": " << res.error;
    EXPECT_EQ(res.tu.droppedChildren, 0u) << file;
  }
}
