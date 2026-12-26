// tests/analysis_test.cpp — AnalysisResult/Defect model + checker registry.
//
// Spec trace: docs/spec/04-interfaces.md §4 (Defect data model),
// docs/spec/03-checkers.md §1 (checker metadata schema),
// docs/impl/0003 T-01/T-02.

#include "analysis/checker.h"
#include "analysis/defect.h"
#include "analysis/driver.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;

namespace {

// The canonical example from spec 04 §4.
Defect makeSpecExample() {
  Defect d;
  d.id = "df-018f3c";
  d.fingerprint = "9f2ac4e7";
  d.checker = {"KGM-NUL-001", "FORWARD_NULL"};
  d.taxonomy.cwe = {476};
  d.integrity = 4;
  d.impact = Impact::High;
  d.state = DefectState::New;
  d.location = {"src/core/parser.c", 142, 9};
  d.function = "parse_header";
  d.events = {
      {1, "assign", "p", "NULL", "", false, false, {"parser.c", 130, 5}},
      {2, "branch", "p", "", "p != NULL", true, false, {"parser.c", 138, 3}},
      {3, "branch", "p", "", "p != NULL", true, true, {"parser.c", 140, 3}},
      {4, "deref", "p", "", "", false, false, {"parser.c", 142, 9}},
  };
  d.notes = {"分岐検査は else 側でのみ失敗する経路"};
  return d;
}

// ---------------------------------------------------------------------------
// Stub checker used by the registry tests (T-03 replaces the invocation with
// the real driver; here the test calls analyzeFunction itself).
// ---------------------------------------------------------------------------

class StubChecker : public Checker {
 public:
  explicit StubChecker(CheckerMeta m) : meta_(std::move(m)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) override {
    ++visits;
    budget.consume(1);
    Defect d;
    d.checker = {meta_.id, meta_.name};
    d.integrity = meta_.integrity;
    d.impact = meta_.impact;
    d.location = {fn.loc.file, static_cast<int>(fn.loc.line), static_cast<int>(fn.loc.col)};
    d.function = fn.name;
    return {std::move(d)};
  }

  int visits = 0;

 private:
  CheckerMeta meta_;
};

std::unique_ptr<StubChecker> makeStub(const std::string& id, const std::string& name,
                                      bool defaultEnabled = true) {
  CheckerMeta m;
  m.id = id;
  m.name = name;
  m.kind = CheckerKind::Defect;
  m.category = "test";
  m.engine = EngineKind::Symbolic;
  m.integrity = 3;
  m.impact = Impact::Low;
  m.defaultEnabled = defaultEnabled;
  return std::make_unique<StubChecker>(std::move(m));
}

// Parse the p1 fixture directory file.
frontend::ParseResult parseFixture(const std::string& name) {
  frontend::ClangFrontend fe;
  return fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/" + name);
}

} // namespace

// ---------------------------------------------------------------------------
// T-01: Defect model
// ---------------------------------------------------------------------------

TEST(AnalysisModel, FieldsRoundTrip) {
  Defect d = makeSpecExample();
  EXPECT_EQ(d.id, "df-018f3c");
  EXPECT_EQ(d.fingerprint, "9f2ac4e7");
  EXPECT_EQ(d.checker.id, "KGM-NUL-001");
  EXPECT_EQ(d.checker.name, "FORWARD_NULL");
  EXPECT_EQ(d.taxonomy.cwe, std::vector<int>{476});
  EXPECT_EQ(d.integrity, 4);
  EXPECT_EQ(impactToString(d.impact), "High");
  EXPECT_EQ(stateToString(d.state), "new");
  EXPECT_EQ(d.location.file, "src/core/parser.c");
  EXPECT_EQ(d.location.line, 142);
  EXPECT_EQ(d.location.column, 9);
  EXPECT_EQ(d.function, "parse_header");
  ASSERT_EQ(d.events.size(), 4u);
  EXPECT_EQ(d.events[0].kind, "assign");
  EXPECT_TRUE(d.events[1].hasTaken);
  EXPECT_FALSE(d.events[1].taken);
  EXPECT_TRUE(d.events[2].hasTaken);
  EXPECT_TRUE(d.events[2].taken);
  EXPECT_EQ(d.events[2].condition, "p != NULL");
  EXPECT_EQ(d.notes, std::vector<std::string>{"分岐検査は else 側でのみ失敗する経路"});
}

TEST(AnalysisModel, DefaultsAreSane) {
  Defect d;
  EXPECT_EQ(d.integrity, 1);
  EXPECT_EQ(stateToString(d.state), "new");
  EXPECT_EQ(impactToString(d.impact), "Medium");
  EXPECT_EQ(d.occurrenceCount, 1);
  EXPECT_TRUE(d.events.empty());
}

TEST(AnalysisModel, JsonShape) {
  const std::string j = defectToJson(makeSpecExample());
  // Key order is fixed (spec 04 §4 document order → determinism).
  const auto idPos = j.find("\"id\"");
  const auto fpPos = j.find("\"fingerprint\"");
  const auto ckPos = j.find("\"checker\"");
  const auto taxPos = j.find("\"taxonomy\"");
  const auto intPos = j.find("\"integrity\"");
  const auto impPos = j.find("\"impact\"");
  const auto stPos = j.find("\"state\"");
  const auto locPos = j.find("\"location\"");
  const auto fnPos = j.find("\"function\"");
  const auto evPos = j.find("\"events\"");
  const auto ntPos = j.find("\"notes\"");
  ASSERT_NE(idPos, std::string::npos);
  EXPECT_LT(idPos, fpPos);
  EXPECT_LT(fpPos, ckPos);
  EXPECT_LT(ckPos, taxPos);
  EXPECT_LT(taxPos, intPos);
  EXPECT_LT(intPos, impPos);
  EXPECT_LT(impPos, stPos);
  EXPECT_LT(stPos, locPos);
  EXPECT_LT(locPos, fnPos);
  EXPECT_LT(fnPos, evPos);
  EXPECT_LT(evPos, ntPos);

  EXPECT_NE(j.find("\"KGM-NUL-001\""), std::string::npos);
  EXPECT_NE(j.find("\"FORWARD_NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"cwe\": [476]"), std::string::npos);
  EXPECT_NE(j.find("\"integrity\": 4"), std::string::npos);
  EXPECT_NE(j.find("\"impact\": \"High\""), std::string::npos);
  EXPECT_NE(j.find("\"state\": \"new\""), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"src/core/parser.c\""), std::string::npos);
  EXPECT_NE(j.find("\"line\": 142"), std::string::npos);
  EXPECT_NE(j.find("\"function\": \"parse_header\""), std::string::npos);
  // Events: assign carries value, branch carries condition+taken.
  EXPECT_NE(j.find("\"seq\": 1"), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"assign\""), std::string::npos);
  EXPECT_NE(j.find("\"value\": \"NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"branch\""), std::string::npos);
  EXPECT_NE(j.find("\"condition\": \"p != NULL\""), std::string::npos);
  EXPECT_NE(j.find("\"taken\": false"), std::string::npos);
  EXPECT_NE(j.find("\"taken\": true"), std::string::npos);
  EXPECT_NE(j.find("\"kind\": \"deref\""), std::string::npos);
  EXPECT_NE(j.find("分岐検査は else 側でのみ失敗する経路"), std::string::npos);
}

TEST(AnalysisModel, JsonEscaping) {
  Defect d = makeSpecExample();
  d.notes = {R"(note with "quote" and \back and
newline)"};
  d.location.file = "a\"b\\c.c";
  const std::string j = defectToJson(d);
  // Expected JSON-escaped forms (plain escapes: no raw-string ambiguity).
  const std::string wantNote = "\"note with \\\"quote\\\" and \\\\back and\\nnewline\"";
  EXPECT_NE(j.find(wantNote), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"a\\\"b\\\\c.c\""), std::string::npos);
}

TEST(AnalysisModel, Determinism) {
  const Defect d = makeSpecExample();
  EXPECT_EQ(defectToJson(d), defectToJson(d));
  // Event order is preserved verbatim.
  const std::string j = defectToJson(d);
  const auto s1 = j.find("\"seq\": 1");
  const auto s4 = j.find("\"seq\": 4");
  ASSERT_NE(s1, std::string::npos);
  EXPECT_LT(s1, s4);
}

TEST(AnalysisModel, JsonErrorPaths) {
  // Default-constructed defect: no events/notes/cwe → empty arrays, no crash.
  Defect bare;
  bare.id = "df-000000";
  bare.checker = {"KGM-LOG-001", "DEAD_CODE"};
  const std::string j = defectToJson(bare);
  EXPECT_NE(j.find("\"cwe\": []"), std::string::npos);
  EXPECT_NE(j.find("\"standards\": []"), std::string::npos);
  EXPECT_NE(j.find("\"events\": []"), std::string::npos);
  EXPECT_NE(j.find("\"notes\": []"), std::string::npos);

  // Empty checker id still round-trips.
  Defect noCk;
  noCk.id = "df-000001";
  EXPECT_NE(defectToJson(noCk).find("\"checker\""), std::string::npos);
}

TEST(AnalysisModel, AnalysisResultJson) {
  AnalysisResult r;
  r.function = "parse_header";
  r.file = "src/core/parser.c";
  r.defects.push_back(makeSpecExample());
  Defect second = makeSpecExample();
  second.id = "df-02b1a0";
  second.integrity = 2;
  second.impact = Impact::Low;
  r.defects.push_back(second);

  const std::string j = resultToJson(r);
  EXPECT_NE(j.find("\"function\": \"parse_header\""), std::string::npos);
  EXPECT_NE(j.find("\"file\": \"src/core/parser.c\""), std::string::npos);
  const auto d1 = j.find("\"df-018f3c\"");
  const auto d2 = j.find("\"df-02b1a0\"");
  ASSERT_NE(d1, std::string::npos);
  EXPECT_LT(d1, d2); // push order preserved

  // Empty result → valid empty array.
  AnalysisResult empty;
  empty.function = "fact";
  empty.file = "c_basic.c";
  EXPECT_NE(resultToJson(empty).find("\"defects\": []"), std::string::npos);
  EXPECT_EQ(resultToJson(empty), resultToJson(empty)); // determinism
}

// ---------------------------------------------------------------------------
// T-02: Checker interface + registry (spec 03 §1 metadata)
// ---------------------------------------------------------------------------

TEST(AnalysisRegistry, MetaRoundTrip) {
  CheckerMeta m;
  m.id = "KGM-NUL-001";
  m.name = "FORWARD_NULL";
  m.kind = CheckerKind::Defect;
  m.category = "null";
  m.engine = EngineKind::Symbolic;
  m.integrity = 4;
  m.impact = Impact::High;
  m.defaultEnabled = true;
  EXPECT_EQ(m.id, "KGM-NUL-001");
  EXPECT_EQ(kindToString(m.kind), "defect");
  EXPECT_EQ(engineToString(m.engine), "symbolic");
  EXPECT_EQ(impactToString(m.impact), "High");
  EXPECT_EQ(kindToString(CheckerKind::Rule), "rule");
  EXPECT_EQ(kindToString(CheckerKind::Metric), "metric");
  EXPECT_EQ(engineToString(EngineKind::Dataflow), "dataflow");
  EXPECT_EQ(engineToString(EngineKind::Taint), "taint");
  EXPECT_EQ(engineToString(EngineKind::Lint), "lint");
  EXPECT_EQ(engineToString(EngineKind::Concurrency), "concurrency");
  EXPECT_EQ(engineToString(EngineKind::Metric), "metric");
  EXPECT_TRUE(m.defaultEnabled);
}

TEST(AnalysisRegistry, RegisterFindOrder) {
  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  reg.add(makeStub("KGM-TEST-002", "STUB_B"));
  reg.add(makeStub("KGM-TEST-003", "STUB_C", /*defaultEnabled=*/false));

  // Registration order is preserved (determinism).
  ASSERT_EQ(reg.all().size(), 3u);
  EXPECT_EQ(reg.all()[0]->meta().id, "KGM-TEST-001");
  EXPECT_EQ(reg.all()[1]->meta().id, "KGM-TEST-002");
  EXPECT_EQ(reg.all()[2]->meta().id, "KGM-TEST-003");

  EXPECT_EQ(reg.findById("KGM-TEST-001")->meta().name, "STUB_A");
  EXPECT_EQ(reg.findById("KGM-TEST-002")->meta().name, "STUB_B");
  EXPECT_EQ(reg.findById("KGM-TEST-003")->meta().name, "STUB_C");
  EXPECT_EQ(reg.findById("KGM-TEST-999"), nullptr);
  EXPECT_EQ(reg.size(), 3u);
}

TEST(AnalysisRegistry, DuplicateAndEmptyIdRejected) {
  CheckerRegistry reg;
  EXPECT_TRUE(reg.add(makeStub("KGM-TEST-001", "STUB_A")));
  EXPECT_FALSE(reg.add(nullptr));                              // null
  EXPECT_FALSE(reg.add(makeStub("KGM-TEST-001", "STUB_DUP"))); // duplicate id
  EXPECT_FALSE(reg.add(makeStub("", "STUB_NOID")));            // empty id
  EXPECT_EQ(reg.size(), 1u);
  EXPECT_EQ(reg.findById("KGM-TEST-001")->meta().name, "STUB_A"); // not clobbered
  EXPECT_EQ(reg.findById("KGM-TEST-002"), nullptr);
}

TEST(AnalysisRegistry, EnabledFilter) {
  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  reg.add(makeStub("KGM-TEST-002", "STUB_B", /*defaultEnabled=*/false));
  reg.add(makeStub("KGM-TEST-003", "STUB_C"));

  auto enabled = reg.enabled();
  ASSERT_EQ(enabled.size(), 2u);
  EXPECT_EQ(enabled[0]->meta().id, "KGM-TEST-001");
  EXPECT_EQ(enabled[1]->meta().id, "KGM-TEST-003");

  // Re-enable via setEnabled (rules override, spec 04 §1.10).
  EXPECT_TRUE(reg.setEnabled("KGM-TEST-002", true));
  EXPECT_EQ(reg.enabled().size(), 3u);
  EXPECT_TRUE(reg.setEnabled("KGM-TEST-001", false));
  auto after = reg.enabled();
  ASSERT_EQ(after.size(), 2u);
  EXPECT_EQ(after[0]->meta().id, "KGM-TEST-002"); // order preserved
  EXPECT_EQ(after[1]->meta().id, "KGM-TEST-003");

  // Unknown id → false; all() unaffected by enable state.
  EXPECT_FALSE(reg.setEnabled("KGM-TEST-999", true));
  EXPECT_EQ(reg.all().size(), 3u);
}

TEST(AnalysisRegistry, StubRunOnFixture) {
  // Real parse: the stub must visit every function of the fixture in
  // declaration order and emit one defect per function.
  auto res = parseFixture("kgm_001.c");
  ASSERT_TRUE(res.ok) << res.error;
  auto fns = ir::collectFunctions(res.tu);
  ASSERT_EQ(fns.size(), 3u);

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  reg.add(makeStub("KGM-TEST-002", "STUB_B", /*defaultEnabled=*/false));

  AnalysisBudget budget; // steps=0: unlimited
  std::vector<Defect> collected;
  for (Checker* c : reg.enabled()) {
    for (const ir::Node* fn : fns) {
      for (Defect d : c->analyzeFunction(*fn, budget))
        collected.push_back(std::move(d));
    }
  }
  ASSERT_EQ(collected.size(), 3u); // only the enabled checker runs
  EXPECT_EQ(collected[0].function, "fact");
  EXPECT_EQ(collected[1].function, "sum");
  EXPECT_EQ(collected[2].function, "main");
  for (const Defect& d : collected) {
    EXPECT_EQ(d.checker.id, "KGM-TEST-001");
    EXPECT_EQ(d.checker.name, "STUB_A");
    EXPECT_EQ(d.integrity, 3);
    EXPECT_EQ(impactToString(d.impact), "Low");
    EXPECT_FALSE(d.location.file.empty());
    EXPECT_GT(d.location.line, 0);
  }

  // Determinism: a second full run produces identical JSON.
  std::vector<Defect> again;
  for (Checker* c : reg.enabled()) {
    for (const ir::Node* fn : fns) {
      for (Defect d : c->analyzeFunction(*fn, budget))
        again.push_back(std::move(d));
    }
  }
  ASSERT_EQ(again.size(), collected.size());
  for (size_t i = 0; i < again.size(); ++i)
    EXPECT_EQ(defectToJson(again[i]), defectToJson(collected[i]));
}

TEST(AnalysisRegistry, EmptyRegistry) {
  CheckerRegistry reg;
  EXPECT_EQ(reg.size(), 0u);
  EXPECT_TRUE(reg.all().empty());
  EXPECT_TRUE(reg.enabled().empty());
  EXPECT_EQ(reg.findById("KGM-TEST-001"), nullptr);
  EXPECT_FALSE(reg.setEnabled("KGM-TEST-001", true));
}

// ---------------------------------------------------------------------------
// T-03: per-function analysis driver
// ---------------------------------------------------------------------------

TEST(AnalysisDriver, VisitsAllFunctions) {
  // Real sample: c_basic.c has add/fact/classify/main (declaration order).
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  std::unique_ptr<StubChecker> a = makeStub("KGM-TEST-001", "STUB_A");
  StubChecker* aPtr = a.get();
  reg.add(std::move(a));
  reg.add(makeStub("KGM-TEST-002", "STUB_B"));

  DriverResult run = runAnalysis(res.tu, reg);
  EXPECT_EQ(run.functionsAnalyzed, 4u);
  EXPECT_EQ(aPtr->visits, 4); // every function visited by every checker
  ASSERT_EQ(run.results.size(), 4u);
  EXPECT_EQ(run.results[0].function, "add");
  EXPECT_EQ(run.results[1].function, "fact");
  EXPECT_EQ(run.results[2].function, "classify");
  EXPECT_EQ(run.results[3].function, "main");
  for (const AnalysisResult& r : run.results) {
    EXPECT_FALSE(r.file.empty());
    EXPECT_EQ(r.defects.size(), 2u); // one per checker
    EXPECT_EQ(r.defects[0].checker.id, "KGM-TEST-001");
    EXPECT_EQ(r.defects[1].checker.id, "KGM-TEST-002");
    EXPECT_EQ(r.defects[0].function, r.function);
  }
}

TEST(AnalysisDriver, DisabledCheckersSkipped) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  std::unique_ptr<StubChecker> a = makeStub("KGM-TEST-001", "STUB_A");
  StubChecker* aPtr = a.get();
  reg.add(std::move(a));
  std::unique_ptr<StubChecker> b = makeStub("KGM-TEST-002", "STUB_B", /*defaultEnabled=*/false);
  StubChecker* bPtr = b.get();
  reg.add(std::move(b));

  DriverResult run = runAnalysis(res.tu, reg);
  EXPECT_EQ(aPtr->visits, 4);
  EXPECT_EQ(bPtr->visits, 0); // disabled: never invoked
  ASSERT_EQ(run.results.size(), 4u);
  EXPECT_EQ(run.results[0].defects.size(), 1u);

  // Enable B mid-flight → next run visits it.
  EXPECT_TRUE(reg.setEnabled("KGM-TEST-002", true));
  DriverResult run2 = runAnalysis(res.tu, reg);
  EXPECT_EQ(bPtr->visits, 4);
  EXPECT_EQ(run2.results[0].defects.size(), 2u);
}

TEST(AnalysisDriver, NoEnabledCheckers) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A", /*defaultEnabled=*/false));
  DriverResult run = runAnalysis(res.tu, reg);
  EXPECT_EQ(run.functionsAnalyzed, 0u);
  EXPECT_TRUE(run.results.empty());
}

TEST(AnalysisDriver, EmptyTuNoFunctions) {
  // kgm_002.c: typedef/enum/struct only → zero functions, no crash.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_002.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  DriverResult run = runAnalysis(res.tu, reg);
  EXPECT_EQ(run.functionsAnalyzed, 0u);
  EXPECT_TRUE(run.results.empty());
}

TEST(AnalysisDriver, Determinism) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  reg.add(makeStub("KGM-TEST-002", "STUB_B"));

  DriverResult r1 = runAnalysis(res.tu, reg);
  DriverResult r2 = runAnalysis(res.tu, reg);
  ASSERT_EQ(r1.results.size(), r2.results.size());
  ASSERT_EQ(r1.results.size(), 4u);
  for (size_t i = 0; i < r1.results.size(); ++i)
    EXPECT_EQ(resultToJson(r1.results[i]), resultToJson(r2.results[i]));
}

// ---------------------------------------------------------------------------
// T-04: budget + check level (spec 02 §7.2/§7.5)
// ---------------------------------------------------------------------------

TEST(AnalysisBudget, Basics) {
  AnalysisBudget b;
  EXPECT_EQ(b.steps, 0u); // default: unlimited
  EXPECT_EQ(b.stepsUsed, 0u);
  EXPECT_FALSE(b.exhausted());
  b.consume();
  EXPECT_FALSE(b.exhausted()); // still unlimited
  b.consume(10);
  EXPECT_EQ(b.stepsUsed, 11u);
  EXPECT_FALSE(b.exhausted());

  b.steps = 5;
  // used (11) already exceeds the limit → exhausted immediately.
  EXPECT_TRUE(b.exhausted());

  AnalysisBudget fresh;
  fresh.steps = 3;
  fresh.consume(2);
  EXPECT_FALSE(fresh.exhausted());
  fresh.consume(1);
  EXPECT_TRUE(fresh.exhausted());
  fresh.consume(10); // over-consume is fine
  EXPECT_TRUE(fresh.exhausted());
}

TEST(AnalysisBudget, LevelMapping) {
  EXPECT_EQ(levelToString(CheckLevel::Fast), "fast");
  EXPECT_EQ(levelToString(CheckLevel::Normal), "normal");
  EXPECT_EQ(levelToString(CheckLevel::Deep), "deep");
  const size_t fast = budgetForLevel(CheckLevel::Fast).steps;
  const size_t normal = budgetForLevel(CheckLevel::Normal).steps;
  const size_t deep = budgetForLevel(CheckLevel::Deep).steps;
  EXPECT_EQ(normal, 100000u); // spec 02 §7.5: 100k paths
  EXPECT_LT(fast, normal);
  EXPECT_LT(normal, deep);
}

TEST(AnalysisBudget, DriverCutoff) {
  // c_basic.c has 4 functions; limit 2 steps with 1 checker (1 step/fn)
  // → cutoff after the 2nd function, partial results.
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));

  DriverOptions opts;
  opts.budget.steps = 2;
  DriverResult run = runAnalysis(res.tu, reg, opts);
  EXPECT_EQ(run.functionsAnalyzed, 2u);
  EXPECT_TRUE(run.budgetExhausted);
  ASSERT_EQ(run.results.size(), 2u);
  EXPECT_EQ(run.results[0].function, "add");
  EXPECT_EQ(run.results[1].function, "fact");
}

TEST(AnalysisBudget, DriverLevelDerivedBudget) {
  // Empty budget → derived from level (Fast = 1000 ≫ 4 functions × 1 step).
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;

  CheckerRegistry reg;
  reg.add(makeStub("KGM-TEST-001", "STUB_A"));
  reg.add(makeStub("KGM-TEST-002", "STUB_B"));

  DriverOptions opts;
  opts.level = CheckLevel::Fast; // budget.steps stays 0 → derived
  DriverResult run = runAnalysis(res.tu, reg, opts);
  EXPECT_EQ(run.functionsAnalyzed, 4u);
  EXPECT_FALSE(run.budgetExhausted);
  ASSERT_EQ(run.results.size(), 4u);
  EXPECT_EQ(run.results[0].defects.size(), 2u);
}
