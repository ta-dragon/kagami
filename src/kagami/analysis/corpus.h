// src/kagami/analysis/corpus.h — labeled corpus runner (T-69).
//
// Spec trace: docs/spec/05-roadmap.md Phase 1 (corpus detection/FP KPI);
// docs/impl/0003 T-69 (depends T-22…T-42).
//
// v0 label contract: the sidecar path is sourcePath + ".expected". Each
// non-empty, non-comment line is "<checker-id> <positive-line>"; '#' starts
// a comment. A missing sidecar is an empty (good) label set. The runner uses
// the existing T-55 deterministic directory analysis and evaluates labels in
// sorted order. File matching accepts relative/absolute spellings of the same
// scanned path, but not different basenames.

#pragma once

#include "backend/parallel.h"

#include <cstddef>
#include <string>
#include <vector>

namespace kagami::analysis {

struct ExpectedDefect {
  std::string checker; ///< stable KGM-* checker id
  int line = 0;        ///< positive 1-based source line
};

struct CorpusLabel {
  std::string file; ///< source path associated with this sidecar
  std::vector<ExpectedDefect> expected;
  std::string error; ///< malformed/unreadable sidecar; empty labels on error
};

/// Load sourcePath + ".expected". Missing sidecar means a good/empty case.
CorpusLabel loadExpected(const std::string& sourcePath);

struct CorpusRate {
  size_t expected = 0;       ///< valid expected labels
  size_t detected = 0;       ///< one-to-one checker/file/line matches
  size_t missed = 0;         ///< expected labels with no matching report
  size_t falsePositives = 0; ///< reports not matched to an expected label
  size_t reported = 0;       ///< all reports, including true positives

  double detectionRate() const;
  double falsePositiveRate() const;
  /// Deterministic human-readable rate report (classic locale, two decimals).
  std::string summary() const;
};

/// Evaluate labels against canonical AnalysisResult rows. Empty inputs and
/// zero denominators are valid and produce zero rates rather than NaN.
CorpusRate evaluateCorpus(const std::vector<CorpusLabel>& labels,
                          const std::vector<AnalysisResult>& results);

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
