// tests/parallel_test.cpp — Backend.Parallel (T-55).

#include "backend/parallel.h"

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::backend;

namespace {

class ParallelStubChecker final : public Checker {
 public:
  explicit ParallelStubChecker(CheckerMeta meta) : meta_(std::move(meta)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) override {
    const int ticket = visits.fetch_add(1, std::memory_order_relaxed) + 1;
    budget.consume(1);
    Defect defect;
    defect.id = "df-run-" + std::to_string(ticket); // cleared by aggregation
    defect.checker = {meta_.id, meta_.name};
    defect.integrity = meta_.integrity;
    defect.impact = meta_.impact;
    defect.location = {fn.loc.file, static_cast<int>(fn.loc.line), static_cast<int>(fn.loc.col)};
    defect.function = fn.name;
    defect.firstSnapshot = "first-" + std::to_string(ticket);
    defect.lastSnapshot = "last-" + std::to_string(ticket);
    return {std::move(defect)};
  }

  std::atomic<int> visits{0};

 private:
  CheckerMeta meta_;
};

std::unique_ptr<ParallelStubChecker> makeStub(ParallelStubChecker** ptr = nullptr) {
  CheckerMeta meta;
  meta.id = "KGM-TEST-001";
  meta.name = "STUB";
  meta.kind = CheckerKind::Defect;
  meta.category = "test";
  meta.engine = EngineKind::Symbolic;
  meta.integrity = 3;
  meta.impact = Impact::Low;
  meta.defaultEnabled = true;
  auto stub = std::make_unique<ParallelStubChecker>(std::move(meta));
  if (ptr)
    *ptr = stub.get();
  return stub;
}

ir::TranslationUnit makeTu(const std::string& file, const std::string& function) {
  ir::TranslationUnit tu;
  tu.file = file;
  tu.arena = std::make_unique<ir::Arena>();
  ir::SourceLocation loc;
  loc.file = file;
  loc.line = 1;
  loc.col = 1;
  auto* root = tu.arena->makeNode(ir::Node::Kind::TranslationUnit, loc);
  tu.root = root;
  auto* fn = tu.arena->makeNode(ir::Node::Kind::Function, loc);
  fn->name = function;
  fn->loc = loc;
  root->kids.push_back(fn);
  return std::move(tu);
}

std::vector<ir::TranslationUnit> makeTus() {
  std::vector<ir::TranslationUnit> tus;
  for (const std::string& file : {"z.c", "a.c", "m.cpp", "b.c"})
    tus.push_back(makeTu(file, "fn-" + file));
  return tus;
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

std::string resultsJson(const ParallelResult& result) {
  std::string out;
  for (const AnalysisResult& result : result.results)
    out += resultToJson(result) + "\n";
  return out;
}

void expectSameErrors(const ParallelResult& a, const ParallelResult& b) {
  ASSERT_EQ(a.errors.size(), b.errors.size());
  for (size_t i = 0; i < a.errors.size(); ++i) {
    EXPECT_EQ(a.errors[i].path, b.errors[i].path);
    EXPECT_EQ(a.errors[i].message, b.errors[i].message);
  }
}

} // namespace

TEST(BackendParallel, JobsOneVersusFour) {
  auto tus = makeTus();
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeStub()));

  ParallelOptions sequential;
  sequential.jobs = 1;
  auto one = parallelAnalyze(tus, registry, sequential);
  ASSERT_TRUE(one.error.empty()) << one.error;
  EXPECT_EQ(one.workers, 1u);

  ParallelOptions parallel;
  parallel.jobs = 4;
  auto four = parallelAnalyze(tus, registry, parallel);
  ASSERT_TRUE(four.error.empty()) << four.error;
  EXPECT_EQ(four.workers, 4u);

  EXPECT_EQ(one.functionsAnalyzed, four.functionsAnalyzed);
  EXPECT_EQ(one.budgetExhausted, four.budgetExhausted);
  EXPECT_EQ(one.tus, four.tus);
  expectSameErrors(one, four);
  EXPECT_EQ(resultsJson(one), resultsJson(four));
  EXPECT_FALSE(resultsJson(one).empty());
}

TEST(BackendParallel, MemoryBudgetAndZeroTasks) {
  ParallelOptions options;
  options.jobs = 1;
  EXPECT_EQ(parallelWorkerCount(options, 8), 1u);

  options.jobs = 4;
  options.memoryBudgetBytes = 2;
  options.bytesPerWorker = 1;
  EXPECT_EQ(parallelWorkerCount(options, 8), 2u); // memory cap wins
  EXPECT_EQ(parallelWorkerCount(options, 0), 0u);

  options.bytesPerWorker = 0;                     // v0: zero disables the memory cap
  EXPECT_EQ(parallelWorkerCount(options, 2), 2u); // TU-count cap still wins
}

TEST(BackendParallel, EmptyInput) {
  std::vector<ir::TranslationUnit> empty;
  CheckerRegistry registry;
  ParallelOptions options;
  auto direct = parallelAnalyze(empty, registry, options);
  EXPECT_NE(direct.error.find("no TU"), std::string::npos);
  EXPECT_TRUE(direct.tus.empty());
  EXPECT_EQ(direct.workers, 0u);

  options.dir =
      (std::filesystem::temp_directory_path() / "kagami_parallel_no_such_dir").generic_string();
  auto dir = parallelAnalyzeDir(options, registry);
  EXPECT_NE(dir.error.find("no TU"), std::string::npos);
  EXPECT_TRUE(dir.tus.empty());
  EXPECT_EQ(dir.workers, 0u);
}

TEST(BackendParallel, NonTuIgnored) {
  auto root = std::filesystem::temp_directory_path() / "kagami_parallel_non_tu";
  std::filesystem::remove_all(root);
  writeFile(root / "a.c", "int a(void){return 1;}");
  writeFile(root / "notes.txt", "not a TU");

  CheckerRegistry registry; // empty registry: parse/scan still exercises the pipeline
  ParallelOptions options;
  options.dir = root.generic_string();
  options.jobs = 1;
  auto result = parallelAnalyzeDir(options, registry);
  ASSERT_TRUE(result.error.empty()) << result.error;
  ASSERT_EQ(result.tus.size(), 1u);
  EXPECT_NE(result.tus[0].find("a.c"), std::string::npos);
  EXPECT_EQ(result.tus[0].find("notes.txt"), std::string::npos);
  EXPECT_TRUE(result.results.empty());
  EXPECT_EQ(result.functionsAnalyzed, 0u);
  std::filesystem::remove_all(root);
}

TEST(BackendParallel, CustomExtensions) {
  auto root = std::filesystem::temp_directory_path() / "kagami_parallel_custom_ext";
  std::filesystem::remove_all(root);
  writeFile(root / "a.h", "int x;");
  writeFile(root / "notes.txt", "not a TU");

  CheckerRegistry registry;
  ParallelOptions options;
  options.dir = root.generic_string();
  options.extensions = {".h"};
  options.jobs = 1;
  auto result = parallelAnalyzeDir(options, registry);
  ASSERT_TRUE(result.error.empty()) << result.error;
  ASSERT_EQ(result.tus.size(), 1u);
  EXPECT_NE(result.tus[0].find("a.h"), std::string::npos);
  EXPECT_EQ(result.tus[0].find("notes.txt"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(BackendParallel, EmptyRegistry) {
  std::vector<ir::TranslationUnit> tus;
  tus.push_back(makeTu("empty.c", "fn"));
  CheckerRegistry registry; // no enabled checkers
  ParallelOptions options;
  options.jobs = 1;
  auto result = parallelAnalyze(tus, registry, options);
  ASSERT_TRUE(result.error.empty()) << result.error;
  EXPECT_TRUE(result.results.empty());
  EXPECT_EQ(result.functionsAnalyzed, 0u);
  EXPECT_FALSE(result.budgetExhausted);
}

TEST(BackendParallel, BudgetExhaustionDeterministic) {
  auto tus = makeTus();
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeStub()));

  DriverOptions driver;
  driver.budget.steps = 1; // each TU gets an isolated one-step budget
  ParallelOptions sequential;
  sequential.jobs = 1;
  auto one = parallelAnalyze(tus, registry, sequential, driver);
  ASSERT_TRUE(one.error.empty()) << one.error;
  EXPECT_TRUE(one.budgetExhausted);

  ParallelOptions parallel;
  parallel.jobs = 4;
  auto four = parallelAnalyze(tus, registry, parallel, driver);
  ASSERT_TRUE(four.error.empty()) << four.error;
  EXPECT_EQ(one.budgetExhausted, four.budgetExhausted);
  EXPECT_EQ(one.functionsAnalyzed, four.functionsAnalyzed);
  EXPECT_EQ(one.tus, four.tus);
  expectSameErrors(one, four);
  EXPECT_EQ(resultsJson(one), resultsJson(four));
}

TEST(BackendParallel, RepeatedRunsStable) {
  auto tus = makeTus();
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeStub()));
  ParallelOptions options;
  options.jobs = 1;

  std::string expected;
  for (int run = 0; run < 3; ++run) {
    auto result = parallelAnalyze(tus, registry, options);
    ASSERT_TRUE(result.error.empty()) << result.error;
    const std::string json = resultsJson(result);
    ASSERT_FALSE(json.empty());
    if (run == 0) {
      expected = json;
    } else {
      EXPECT_EQ(json, expected) << "run " << run;
    }
  }
}
