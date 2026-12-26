// tests/null_returns_test.cpp — KGM-NUL-002 NULL_RETURNS (T-23).
//
// Spec trace: docs/spec/03-checkers.md (null category); impl 0003 T-23.
// Fixture kgm_017.c: findIt (null-returning) + bad/good callers.

#include "analysis/budget.h"
#include "checkers/null_returns.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <memory>
#include <set>
#include <string>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::checkers;

namespace {

ir::Node* findFn(ir::TranslationUnit& tu, const std::string& name) {
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn->name == name)
      return fn;
  }
  return nullptr;
}

/// Test-side collection: pointer-typed functions with a literal-0
/// return (Unexposed wrappers unwrapped).
std::set<std::string> collectNullReturners(ir::TranslationUnit& tu) {
  std::set<std::string> out;
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    // Only pointer-typed functions can "return null".
    std::string ts = ir::typeToString(fn->type);
    if (ts.find('*') == std::string::npos)
      continue;
    for (ir::Node* k : fn->kids) {
      if (!k || k->kind != ir::Node::Kind::Compound)
        continue;
      for (ir::Node* s : k->kids) {
        if (!s || s->kind != ir::Node::Kind::Return || s->kids.empty())
          continue;
        const ir::Node* v = s->kids.front();
        while ((v->kind == ir::Node::Kind::ParenExpr || v->kind == ir::Node::Kind::Unexposed) &&
               v->kids.size() == 1 && v->kids.front()) {
          v = v->kids.front();
        }
        if (v->kind == ir::Node::Kind::IntegerLiteral && v->intValue && *v->intValue == 0) {
          out.insert(fn->name);
        }
      }
    }
  }
  return out;
}

std::vector<Defect> runChecker(ir::TranslationUnit& tu, const std::string& fnName) {
  ir::Node* fn = findFn(tu, fnName);
  EXPECT_TRUE(fn) << fnName;
  NullReturnsChecker checker;
  for (const std::string& name : collectNullReturners(tu))
    checker.addNullReturnFunction(name);
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

} // namespace

TEST(NullReturns, Meta) {
  NullReturnsChecker c;
  EXPECT_EQ(c.meta().id, "KGM-NUL-002");
  EXPECT_EQ(c.meta().name, "NULL_RETURNS");
  EXPECT_EQ(c.meta().category, "null");
  EXPECT_EQ(c.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(c.meta().impact, Impact::High);
  EXPECT_TRUE(c.meta().defaultEnabled);
}

TEST(NullReturns, RegistryCollection) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_017.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto fns = collectNullReturners(res.tu);
  EXPECT_TRUE(fns.count("findIt"));
  EXPECT_FALSE(fns.count("nullRetBad"));
  EXPECT_FALSE(fns.count("nullRetGood"));
}

TEST(NullReturns, BadCallerDetects) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_017.c");
  ASSERT_TRUE(res.ok) << res.error;

  auto defects = runChecker(res.tu, "nullRetBad");
  ASSERT_EQ(defects.size(), 1u);
  const Defect& d = defects[0];
  EXPECT_EQ(d.checker.id, "KGM-NUL-002");
  EXPECT_EQ(d.checker.name, "NULL_RETURNS");
  EXPECT_EQ(d.function, "nullRetBad");
  EXPECT_EQ(d.location.line, 13); // the *p deref
  EXPECT_EQ(d.taxonomy.cwe[0], 476);
  EXPECT_EQ(d.integrity, 2); // possible, not proven
  EXPECT_EQ(d.impact, Impact::High);
  bool sawDeref = false;
  for (const DefectEvent& e : d.events) {
    if (e.kind == "deref" && e.symbol == "p")
      sawDeref = true;
  }
  EXPECT_TRUE(sawDeref);
}

TEST(NullReturns, GoodCallerClean) {
  // if (p != 0) guards the deref.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_017.c");
  ASSERT_TRUE(res.ok) << res.error;
  EXPECT_TRUE(runChecker(res.tu, "nullRetGood").empty());
}

TEST(NullReturns, Determinism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_017.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto r1 = runChecker(res.tu, "nullRetBad");
  auto r2 = runChecker(res.tu, "nullRetBad");
  ASSERT_EQ(r1.size(), r2.size());
  ASSERT_EQ(r1.size(), 1u);
  EXPECT_EQ(r1[0].location.line, r2[0].location.line);
  EXPECT_EQ(r1[0].location.column, r2[0].location.column);
  EXPECT_EQ(r1[0].integrity, r2[0].integrity);
  ASSERT_EQ(r1[0].events.size(), r2[0].events.size());
  for (size_t i = 0; i < r1[0].events.size(); ++i) {
    EXPECT_EQ(r1[0].events[i].seq, r2[0].events[i].seq);
    EXPECT_EQ(r1[0].events[i].kind, r2[0].events[i].kind);
    EXPECT_EQ(r1[0].events[i].symbol, r2[0].events[i].symbol);
  }
}