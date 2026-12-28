// src/kagami/analysis/corpus.h — labeled corpus runner (T-69).
//
// Spec trace: docs/spec/05-roadmap.md Phase 1 (corpus detection/FP KPI);
// docs/impl/0003 T-69 (depends T-22…T-42).
//
// Label contract: the sidecar path is sourcePath + ".expected".
//   <checker-id> <line>[|<line>...]   one expected defect (any listed line)
//   allow <checker-id> <line>         overlapping report: neither TP nor FP
//   # <key>: <value>                  metadata (target/family/origin/author/
//                                     reviewer/reason); other '#' text is a comment
// A missing sidecar is an empty (good) label set. File matching accepts
// relative/absolute spellings of the same scanned path, but not different
// basenames.
//
// Metrics (R06): Recall = TP/(TP+FN), FDR = FP/(TP+FP), FPR = FP/(FP+TN). FDR
// counts reports. FPR counts predefined (checker x negative case) pairs: each
// case whose target is "<checker> negative" is one pair for that checker.

#pragma once

#include "backend/parallel.h"

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace kagami::analysis {

struct ExpectedDefect {
  std::string checker;       ///< stable KGM-* checker id
  int line = 0;              ///< positive 1-based source line
  std::vector<int> altLines; ///< other lines where the same defect may be reported
};

struct CorpusLabel {
  std::string file; ///< source path associated with this sidecar
  std::vector<ExpectedDefect> expected;
  std::string error; ///< malformed/unreadable sidecar; empty labels on error
  std::vector<ExpectedDefect> allowed{};
  std::string target{};  ///< checker the case was written for; empty = none
  bool positive = false; ///< meaningful only with a target
  std::string family{}, origin{}, author{}, reviewer{}, reason{};
};

/// Load sourcePath + ".expected". Missing sidecar means a good/empty case.
CorpusLabel loadExpected(const std::string& sourcePath);

/// A ratio with its 95% Wilson score interval. Invalid (N/A) when total == 0.
struct Proportion {
  size_t count = 0;
  size_t total = 0;

  bool valid() const { return total != 0; }
  double value() const; ///< 0 when invalid
  double lower() const; ///< 0 when invalid
  double upper() const; ///< 0 when invalid
  /// "12.50% [3.10, 40.00] (2/16)" or "N/A".
  std::string text() const;
};

struct CheckerStats {
  size_t tp = 0;
  size_t fn = 0;
  size_t fp = 0;     ///< false reports by this checker, in any case
  size_t pairFp = 0; ///< negative cases of this checker where it reported
  size_t tn = 0;     ///< negative cases of this checker where it stayed silent
  size_t positiveCases = 0;
  size_t negativeCases = 0;

  Proportion recall() const { return {tp, tp + fn}; }
  Proportion fdr() const { return {fp, tp + fp}; }
  Proportion fpr() const { return {pairFp, pairFp + tn}; }
};

struct CorpusRate {
  size_t expected = 0;       ///< valid expected labels
  size_t detected = 0;       ///< one-to-one checker/file/line matches
  size_t missed = 0;         ///< expected labels with no matching report
  size_t falsePositives = 0; ///< reports not matched to an expected label
  size_t reported = 0;       ///< all scored reports, including true positives
  size_t cases = 0;          ///< labeled source files
  size_t failedCases = 0;    ///< cases that failed to analyze (labels count as FN)
  CheckerStats total;        ///< sum over checkers
  std::map<std::string, CheckerStats> checkers;
  std::vector<std::string> missedKeys; ///< "<file>:<checker>:<line>", sorted

  /// Deterministic one-line totals (classic locale, two decimals).
  std::string summary() const;
  /// Per-checker and total table with intervals.
  std::string table() const;
};

/// Evaluate labels against canonical AnalysisResult rows. failedFiles lists the
/// cases that could not be analyzed; they are never counted as true negatives.
CorpusRate evaluateCorpus(const std::vector<CorpusLabel>& labels,
                          const std::vector<AnalysisResult>& results,
                          const std::vector<std::string>& failedFiles = {});

struct CorpusResult {
  std::vector<CorpusLabel> labels; ///< sorted by the T-43 scan
  std::vector<AnalysisResult> results;
  std::vector<backend::ParallelError> errors;
  std::string error; ///< global scan/analysis or first label error
  size_t functionsAnalyzed = 0;
  bool budgetExhausted = false;
  CorpusRate rate;
};

/// Run the T-55 directory runner and attach .expected labels/rate report.
CorpusResult runCorpus(const backend::ParallelOptions& options, const CheckerRegistry& registry,
                       const DriverOptions& driverOptions = {});

} // namespace kagami::analysis
