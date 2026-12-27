// tests/corpus_test.cpp — T-69 labeled corpus runner and rate report.
//
// Spec trace: docs/spec/05-roadmap.md Phase 1 (detection/FP KPI);
// docs/impl/0003 T-69. The real runner uses the isolated unused fixture:
// its three expected defects are lines 9, 14 and 27 in kgm_038.c.expected.

#include "analysis/corpus.h"
#include "cli/analyze.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;

namespace {

Defect labeledDefect(const std::string& checker, const std::string& file, int line) {
  Defect defect;
  defect.checker.id = checker;
  defect.checker.name = "CORPUS_TEST";
  defect.location.file = file;
  defect.location.line = line;
  defect.location.column = 1;
  defect.function = "corpusFunction";
  return defect;
}

AnalysisResult labeledResult(const std::string& file, std::vector<Defect> defects) {
  AnalysisResult result;
  result.file = file;
  result.function = "corpusFunction";
  result.defects = std::move(defects);
  return result;
}

} // namespace

TEST(Corpus, Rate) {
  std::vector<CorpusLabel> labels;
  CorpusLabel label;
  label.file = "corpus.c";
  label.expected = {{"KGM-TEST-001", 10}, {"KGM-TEST-002", 20}};
  labels.push_back(std::move(label));

  std::vector<Defect> defects;
  defects.push_back(labeledDefect("KGM-TEST-001", "corpus.c", 10)); // true positive
  defects.push_back(labeledDefect("KGM-TEST-002", "corpus.c", 21)); // wrong line
  defects.push_back(labeledDefect("KGM-TEST-999", "corpus.c", 30)); // unexpected checker
  std::vector<AnalysisResult> results;
  results.push_back(labeledResult("corpus.c", std::move(defects)));

  const CorpusRate rate = evaluateCorpus(labels, results);
  EXPECT_EQ(rate.expected, 2u);
  EXPECT_EQ(rate.detected, 1u);
  EXPECT_EQ(rate.missed, 1u);
  EXPECT_EQ(rate.falsePositives, 2u);
  EXPECT_EQ(rate.reported, 3u);
  EXPECT_NEAR(rate.detectionRate(), 0.5, 1e-12);
  EXPECT_NEAR(rate.falsePositiveRate(), 2.0 / 3.0, 1e-12);
  EXPECT_NE(rate.summary().find("expected=2 detected=1 missed=1"), std::string::npos);
  EXPECT_NE(rate.summary().find("false_positives=2 reported=3"), std::string::npos);

  // Empty corpus and zero denominators are deterministic, not NaN.
  const CorpusRate empty = evaluateCorpus({}, {});
  EXPECT_EQ(empty.expected, 0u);
  EXPECT_EQ(empty.reported, 0u);
  EXPECT_DOUBLE_EQ(empty.detectionRate(), 0.0);
  EXPECT_DOUBLE_EQ(empty.falsePositiveRate(), 0.0);
  EXPECT_EQ(empty.summary(), CorpusRate{}.summary());
}

TEST(Corpus, Labels) {
  const std::string source = std::string(KAGAMI_P1_FIXTURES_DIR) + "/unused/kgm_038.c";
  CorpusLabel label = loadExpected(source);
  ASSERT_TRUE(label.error.empty()) << label.error;
  EXPECT_EQ(label.file, source);
  ASSERT_EQ(label.expected.size(), 3u);
  EXPECT_EQ(label.expected[0].checker, "KGM-STY-001");
  EXPECT_EQ(label.expected[0].line, 9);
  EXPECT_EQ(label.expected[1].checker, "KGM-STY-001");
  EXPECT_EQ(label.expected[1].line, 14);
  EXPECT_EQ(label.expected[2].checker, "KGM-STY-003");
  EXPECT_EQ(label.expected[2].line, 27);

  const std::filesystem::path bad =
      std::filesystem::temp_directory_path() / "kagami_t69_bad_labels.c";
  {
    std::ofstream out(bad);
    out << "int f(void) { return 0; }\n";
  }
  {
    std::ofstream out(bad.string() + ".expected");
    out << "KGM-TEST-001 not-a-line\n";
  }
  CorpusLabel malformed = loadExpected(bad.generic_string());
  EXPECT_FALSE(malformed.error.empty());
  EXPECT_TRUE(malformed.expected.empty());
  std::filesystem::remove(bad);
  std::filesystem::remove(bad.string() + ".expected");

  const std::filesystem::path good =
      std::filesystem::temp_directory_path() / "kagami_t69_good_labels.c";
  {
    std::ofstream out(good);
    out << "int good(void) { return 0; }\n";
  }
  CorpusLabel missing = loadExpected(good.generic_string());
  EXPECT_TRUE(missing.error.empty());
  EXPECT_TRUE(missing.expected.empty()); // missing sidecar = good case
  std::filesystem::remove(good);
}

TEST(Corpus, Runner) {
  CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));

  backend::ParallelOptions options;
  options.dir = std::string(KAGAMI_P1_FIXTURES_DIR) + "/unused";
  options.jobs = 1; // deterministic sequential T-55 runner
  CorpusResult run = runCorpus(options, registry);
  ASSERT_TRUE(run.error.empty()) << run.error;
  ASSERT_EQ(run.labels.size(), 1u);
  EXPECT_TRUE(run.labels[0].error.empty()) << run.labels[0].error;

  EXPECT_EQ(run.rate.expected, 3u);
  EXPECT_EQ(run.rate.detected, 3u);
  EXPECT_EQ(run.rate.missed, 0u);
  EXPECT_EQ(run.rate.falsePositives, 0u);
  EXPECT_EQ(run.rate.reported, 3u);
  EXPECT_DOUBLE_EQ(run.rate.detectionRate(), 1.0);
  EXPECT_DOUBLE_EQ(run.rate.falsePositiveRate(), 0.0);
  EXPECT_NE(run.rate.summary().find("expected=3 detected=3 missed=0"), std::string::npos);
  EXPECT_NE(run.rate.summary().find("detection_rate=100.00% fp_rate=0.00%"), std::string::npos);

  // The good half of the bad/good fixture remains silent.
  for (const AnalysisResult& result : run.results) {
    if (result.function == "usedVariable" || result.function == "usedStatic" ||
        result.function == "exportedUnused" || result.function == "main" ||
        result.function == "unusedParameter")
      EXPECT_TRUE(result.defects.empty()) << result.function;
  }

  CorpusResult again = runCorpus(options, registry);
  ASSERT_TRUE(again.error.empty()) << again.error;
  EXPECT_EQ(run.rate.summary(), again.rate.summary());
}
