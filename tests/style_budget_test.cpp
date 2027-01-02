// tests/style_budget_test.cpp — T-68 style-only vs full speed budget.
//
// Spec trace: docs/spec/06-oss-parity.md §4.1/§9 (lint-only fast path);
// docs/impl/0003 T-68 (depends T-67).
// The benchmark uses the real c_basic.c driver input and two deterministic
// checkers: a symbolic checker with volatile work and a lint checker with no
// symbolic work. styleOnly must skip the symbolic checker while preserving
// registry order for the lint checker.

#include "analysis/driver.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;

namespace {

volatile size_t benchmarkSink = 0;

class WorkChecker final : public Checker {
 public:
  WorkChecker(CheckerMeta meta, size_t work, bool full)
      : meta_(std::move(meta)), work_(work), full_(full) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) override {
    if (!full_)
      return {}; // lint pass: no symbolic budget or work
    ++visits;
    budget.consume(1);
    // Volatile accesses prevent the compiler from removing the full-path work.
    for (size_t i = 0; i < work_; ++i)
      benchmarkSink = benchmarkSink + i;

    Defect defect;
    defect.checker = {meta_.id, meta_.name};
    defect.integrity = 1;
    defect.impact = Impact::Low;
    defect.location = {fn.loc.file, static_cast<int>(fn.loc.line), static_cast<int>(fn.loc.col)};
    defect.function = fn.name;
    defect.notes = {"full symbolic work"};
    return {std::move(defect)};
  }

  size_t visits = 0;

 private:
  CheckerMeta meta_;
  size_t work_;
  bool full_;
};

std::unique_ptr<WorkChecker> makeWorkChecker(EngineKind engine, size_t work, bool full) {
  CheckerMeta meta;
  meta.id = full ? "KGM-TEST-FULL" : "KGM-STY-901";
  meta.name = full ? "FULL_WORK" : "LINT_WORK";
  meta.kind = CheckerKind::Defect;
  meta.category = "test";
  meta.engine = engine;
  meta.integrity = 1;
  meta.impact = Impact::Low;
  meta.defaultEnabled = true;
  return std::make_unique<WorkChecker>(std::move(meta), work, full);
}

size_t countFullDefects(const DriverResult& run) {
  size_t count = 0;
  for (const AnalysisResult& result : run.results) {
    for (const Defect& defect : result.defects) {
      if (defect.checker.id == "KGM-TEST-FULL")
        ++count;
    }
  }
  return count;
}

long long elapsedNs(std::chrono::steady_clock::time_point start) {
  const auto end = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
}

} // namespace

TEST(StyleBudget, SpeedRatio) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/c_basic.c");
  ASSERT_TRUE(res.ok) << res.error;
  const auto functions = ir::collectFunctions(res.tu);
  ASSERT_EQ(functions.size(), 4u);

  CheckerRegistry registry;
  auto full = makeWorkChecker(EngineKind::Symbolic, 200000, true);
  WorkChecker* fullPtr = full.get();
  ASSERT_TRUE(registry.add(std::move(full)));
  ASSERT_TRUE(registry.add(makeWorkChecker(EngineKind::Lint, 0, false)));

  DriverOptions options;
  options.budget.steps = 1000000; // keep the synthetic full run below the cap
  options.styleOnly = true;

  const auto styleStart = std::chrono::steady_clock::now();
  auto style = runAnalysis(res.tu, registry, options);
  long long styleNs = elapsedNs(styleStart);
  // The shortest of five: other processes may have interrupted one run.
  for (int i = 0; i < 4; ++i) {
    const auto start = std::chrono::steady_clock::now();
    (void)runAnalysis(res.tu, registry, options);
    styleNs = std::min(styleNs, elapsedNs(start));
  }
  EXPECT_EQ(fullPtr->visits, 0u); // style-only never enters the symbolic checker
  EXPECT_EQ(countFullDefects(style), 0u);
  EXPECT_EQ(style.functionsAnalyzed, functions.size()); // lint still visits every function
  EXPECT_FALSE(style.budgetExhausted);

  options.styleOnly = false;
  const auto fullStart = std::chrono::steady_clock::now();
  auto fullRun = runAnalysis(res.tu, registry, options);
  const long long fullNs = elapsedNs(fullStart);
  EXPECT_EQ(fullPtr->visits, functions.size());
  EXPECT_EQ(countFullDefects(fullRun), functions.size());
  EXPECT_FALSE(fullRun.budgetExhausted);

  // A zero-duration style run is clamped to 1 ns; the synthetic full path does
  // enough volatile work that the >=5x requirement is stable in Debug ctest.
  const long long styleNsForRatio = styleNs > 0 ? styleNs : 1;
  EXPECT_GE(fullNs, styleNsForRatio * 5) << "full_ns=" << fullNs << " style_ns=" << styleNs;
}
