// tests/unused_test.cpp — T-67 unusedVariable / unusedFunction.
//
// Spec trace: docs/spec/03-checkers.md §5 (KGM-STY-001/003);
// docs/spec/06-oss-parity.md §4/§12; impl 0003 T-67.
// Fixture kgm_038.c: used/unused local, assignment-only local, unused
// parameter, reachable/unreachable static functions, an exported root and
// a main entry root.

#include "analysis/driver.h"
#include "checkers/unused_function.h"
#include "checkers/unused_variable.h"
#include "cli/analyze.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::checkers;

namespace {

frontend::ParseResult parseFixture(const std::string& name = "unused/kgm_038.c") {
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

std::vector<Defect> runVariable(ir::TranslationUnit& tu, const std::string& fnName) {
  ir::Node* fn = findFn(tu, fnName);
  EXPECT_TRUE(fn) << fnName;
  UnusedVariableChecker checker;
  AnalysisBudget budget;
  return fn ? checker.analyzeFunction(*fn, budget) : std::vector<Defect>{};
}

std::vector<AnalysisResult> runFunctionTU(ir::TranslationUnit& tu) {
  UnusedFunctionChecker checker;
  AnalysisBudget budget;
  return checker.analyzeTranslationUnit(tu, budget);
}

} // namespace

TEST(UnusedVariable, Meta) {
  UnusedVariableChecker checker;
  EXPECT_EQ(checker.meta().id, "KGM-STY-001");
  EXPECT_EQ(checker.meta().name, "UNUSED_VARIABLE");
  EXPECT_EQ(checker.meta().category, "style");
  EXPECT_EQ(checker.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(checker.meta().engine, EngineKind::Lint);
  EXPECT_EQ(checker.meta().integrity, 1);
  EXPECT_EQ(checker.meta().impact, Impact::Low);
  EXPECT_TRUE(checker.meta().defaultEnabled);
}

TEST(UnusedVariable, BadGoodPairs) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  EXPECT_TRUE(runVariable(res.tu, "usedVariable").empty());

  auto unused = runVariable(res.tu, "unusedVariable");
  ASSERT_EQ(unused.size(), 1u);
  const Defect& defect = unused[0];
  EXPECT_EQ(defect.checker.id, "KGM-STY-001");
  EXPECT_EQ(defect.checker.name, "UNUSED_VARIABLE");
  EXPECT_EQ(defect.function, "unusedVariable");
  EXPECT_EQ(defect.location.line, 9); // int x = 1;
  EXPECT_EQ(defect.integrity, 1);
  EXPECT_EQ(defect.impact, Impact::Low);
  ASSERT_FALSE(defect.notes.empty());
  EXPECT_NE(defect.notes[0].find("unused local variable 'x'"), std::string::npos);
  EXPECT_NE(defect.notes[0].find("no read"), std::string::npos);

  auto assigned = runVariable(res.tu, "assignedOnlyVariable");
  ASSERT_EQ(assigned.size(), 1u);
  EXPECT_EQ(assigned[0].function, "assignedOnlyVariable");
  EXPECT_EQ(assigned[0].location.line, 14); // int x; (plain = is only a Def)
  EXPECT_NE(assigned[0].notes[0].find("unused local variable 'x'"), std::string::npos);

  // KGM-STY-002 owns unused parameters; this v0 checker is local-only.
  EXPECT_TRUE(runVariable(res.tu, "unusedParameter").empty());
}

TEST(UnusedVariable, DeterminismAndErrorPaths) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto first = runVariable(res.tu, "unusedVariable");
  auto second = runVariable(res.tu, "unusedVariable");
  ASSERT_EQ(first.size(), 1u);
  ASSERT_EQ(second.size(), first.size());
  EXPECT_EQ(first[0].location.line, second[0].location.line);
  EXPECT_EQ(first[0].location.column, second[0].location.column);
  EXPECT_EQ(first[0].notes, second[0].notes);
  EXPECT_EQ(first[0].checker.id, second[0].checker.id);
  EXPECT_EQ(first[0].integrity, second[0].integrity);
  EXPECT_EQ(first[0].impact, second[0].impact);

  UnusedVariableChecker checker;
  AnalysisBudget budget;
  ir::Node notFunction;
  notFunction.kind = ir::Node::Kind::Record;
  EXPECT_TRUE(checker.analyzeFunction(notFunction, budget).empty());

  ir::TranslationUnit empty;
  empty.arena = std::make_unique<ir::Arena>();
  ir::Node* prototype = empty.arena->makeNode(ir::Node::Kind::Function);
  prototype->name = "prototypeOnly";
  EXPECT_TRUE(checker.analyzeFunction(*prototype, budget).empty());

  ir::Node* fn = empty.arena->makeNode(ir::Node::Kind::Function);
  fn->name = "invalidLoc";
  ir::Node* body = empty.arena->makeNode(ir::Node::Kind::Compound);
  ir::Node* var = empty.arena->makeNode(ir::Node::Kind::Var);
  var->name = "x"; // invalid source location: v0 skips the report
  body->kids.push_back(var);
  fn->kids.push_back(body);
  EXPECT_TRUE(checker.analyzeFunction(*fn, budget).empty());
}

TEST(UnusedFunction, Meta) {
  UnusedFunctionChecker checker;
  EXPECT_EQ(checker.meta().id, "KGM-STY-003");
  EXPECT_EQ(checker.meta().name, "UNUSED_FUNCTION");
  EXPECT_EQ(checker.meta().category, "unusedFunction");
  EXPECT_EQ(checker.meta().kind, CheckerKind::Defect);
  EXPECT_EQ(checker.meta().engine, EngineKind::Lint);
  EXPECT_EQ(checker.meta().integrity, 1);
  EXPECT_EQ(checker.meta().impact, Impact::Low);
  EXPECT_TRUE(checker.meta().defaultEnabled);
}

TEST(UnusedFunction, WholeTuReachability) {
  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;

  ir::Node* usedStatic = findFn(res.tu, "usedStatic");
  ir::Node* unusedStatic = findFn(res.tu, "unusedStatic");
  ir::Node* caller = findFn(res.tu, "caller");
  ir::Node* exported = findFn(res.tu, "exportedUnused");
  ir::Node* mainFn = findFn(res.tu, "main");
  ASSERT_TRUE(usedStatic);
  ASSERT_TRUE(unusedStatic);
  ASSERT_TRUE(caller);
  ASSERT_TRUE(exported);
  ASSERT_TRUE(mainFn);
  EXPECT_TRUE(usedStatic->isInternal);
  EXPECT_TRUE(unusedStatic->isInternal);
  EXPECT_TRUE(caller->isExported);
  EXPECT_TRUE(exported->isExported);
  EXPECT_TRUE(mainFn->isEntry);

  auto results = runFunctionTU(res.tu);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].function, "unusedStatic");
  ASSERT_EQ(results[0].defects.size(), 1u);
  const Defect& defect = results[0].defects[0];
  EXPECT_EQ(defect.checker.id, "KGM-STY-003");
  EXPECT_EQ(defect.checker.name, "UNUSED_FUNCTION");
  EXPECT_EQ(defect.function, "unusedStatic");
  EXPECT_EQ(defect.location.line, 27); // static int unusedStatic(void)
  EXPECT_EQ(defect.integrity, 1);
  EXPECT_EQ(defect.impact, Impact::Low);
  ASSERT_FALSE(defect.notes.empty());
  EXPECT_NE(defect.notes[0].find("unused function 'unusedStatic'"), std::string::npos);
  EXPECT_NE(defect.notes[0].find("no entry/export reachability"), std::string::npos);

  // The ordinary driver still visits every function, then merges the TU-only
  // result into the matching (initially empty) per-function result row.
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(std::make_unique<UnusedFunctionChecker>()));
  auto run = runAnalysis(res.tu, registry);
  size_t found = 0;
  for (const AnalysisResult& result : run.results) {
    for (const Defect& defect : result.defects) {
      if (defect.checker.id == "KGM-STY-003") {
        ++found;
        EXPECT_EQ(result.function, "unusedStatic");
        EXPECT_EQ(defect.function, "unusedStatic");
      }
    }
  }
  EXPECT_EQ(found, 1u);
  EXPECT_EQ(run.functionsAnalyzed, ir::collectFunctions(res.tu).size());
}

TEST(UnusedFunction, EmptyPrototypeAndDeterminism) {
  UnusedFunctionChecker checker;
  AnalysisBudget budget;
  ir::TranslationUnit empty;
  EXPECT_TRUE(checker.analyzeTranslationUnit(empty, budget).empty());

  ir::TranslationUnit manual;
  manual.arena = std::make_unique<ir::Arena>();
  manual.root = manual.arena->makeNode(ir::Node::Kind::TranslationUnit);
  ir::Node* prototype = manual.arena->makeNode(ir::Node::Kind::Function);
  prototype->name = "internalPrototype";
  prototype->isInternal = true;
  prototype->loc.file = "manual.c";
  prototype->loc.line = 1;
  prototype->loc.col = 1;
  manual.root->kids.push_back(prototype); // no Compound body: not a candidate

  ir::Node* invalid = manual.arena->makeNode(ir::Node::Kind::Function);
  invalid->name = "invalidInternal";
  invalid->isInternal = true;
  ir::Node* body = manual.arena->makeNode(ir::Node::Kind::Compound);
  invalid->kids.push_back(body);
  manual.root->kids.push_back(invalid); // invalid source location: skipped
  EXPECT_TRUE(checker.analyzeTranslationUnit(manual, budget).empty());

  auto prototypeRes = parseFixture("kgm_003.c");
  ASSERT_TRUE(prototypeRes.ok) << prototypeRes.error;
  EXPECT_TRUE(runFunctionTU(prototypeRes.tu).empty()); // external roots/prototype only

  auto res = parseFixture();
  ASSERT_TRUE(res.ok) << res.error;
  auto first = runFunctionTU(res.tu);
  auto second = runFunctionTU(res.tu);
  ASSERT_EQ(first.size(), 1u);
  ASSERT_EQ(second.size(), first.size());
  EXPECT_EQ(resultToJson(first[0]), resultToJson(second[0]));
}

TEST(Unused, DefaultRegistry25) {
  CheckerRegistry defaults;
  ASSERT_TRUE(cli::registerDefaultCheckers(defaults));
  ASSERT_EQ(defaults.size(), 35u);
  ASSERT_NE(defaults.findById("KGM-STY-001"), nullptr);
  ASSERT_NE(defaults.findById("KGM-STY-003"), nullptr);

  const auto& all = defaults.all();
  ASSERT_EQ(all.size(), 35u);
  EXPECT_EQ(all[23]->meta().id, "KGM-STY-001");
  EXPECT_EQ(all[24]->meta().id, "KGM-STY-003");
}
