// src/kagami/analysis/corpus.cpp — labeled corpus runner (T-69).
//
// Spec trace: docs/spec/05-roadmap.md Phase 1; impl 0003 T-69.
// The sidecar and rate semantics are documented in analysis/corpus.h.

#include "analysis/corpus.h"

#include "core/path.h"

#include "capture/capture.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <system_error>
#include <tuple>

namespace kagami::analysis {

namespace {

std::string normalizeFile(std::string file) {
  std::replace(file.begin(), file.end(), '\\', '/');
  while (file.rfind("./", 0) == 0)
    file.erase(0, 2);
  return file;
}

bool pathSuffix(const std::string& longer, const std::string& shorter) {
  if (shorter.empty() || longer.size() <= shorter.size())
    return false;
  const size_t pos = longer.size() - shorter.size();
  if (longer.compare(pos, shorter.size(), shorter) != 0)
    return false;
  return pos == 0 || longer[pos - 1] == '/';
}

bool sameFile(const std::string& labelFile, const std::string& actualFile) {
  const std::string label = normalizeFile(labelFile);
  const std::string actual = normalizeFile(actualFile);
  if (label == actual)
    return true;
  // The frontend may spell the same scanned file relative to the process
  // cwd while libclang reports an absolute path (or vice versa).
  return pathSuffix(label, actual) || pathSuffix(actual, label);
}

struct ExpectedEntry {
  std::string file;
  std::string checker;
  int line = 0;
  std::vector<int> altLines;

  bool accepts(int reported) const {
    return reported == line ||
           std::find(altLines.begin(), altLines.end(), reported) != altLines.end();
  }
};

struct ActualEntry {
  std::string file;
  std::string checker;
  int line = 0;
  std::string function;
  std::string json;
  bool matched = false;
  bool allowed = false;
};

std::string trim(const std::string& text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
    return {};
  const size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

CorpusLabel invalidLabel(const std::string& file, const std::string& error) {
  CorpusLabel out;
  out.file = file;
  out.error = error;
  return out;
}

} // namespace

namespace {

bool parseLine(const std::string& number, int& out) {
  errno = 0;
  char* end = nullptr;
  const long parsed = std::strtol(number.c_str(), &end, 10);
  if (errno == ERANGE || end == number.c_str() || !end || *end != '\0' || parsed <= 0 ||
      parsed > static_cast<long>(std::numeric_limits<int>::max()))
    return false;
  out = static_cast<int>(parsed);
  return true;
}

// "# key: value" comments carry the case metadata.
void parseMetadata(const std::string& comment, CorpusLabel& out) {
  const size_t colon = comment.find(':');
  if (colon == std::string::npos)
    return;
  const std::string key = trim(comment.substr(0, colon));
  const std::string value = trim(comment.substr(colon + 1));
  if (key == "target") {
    std::istringstream in(value);
    std::string polarity;
    in >> out.target >> polarity;
    out.positive = polarity == "positive";
    if (polarity != "positive" && polarity != "negative")
      out.error = "invalid target metadata: " + value;
  } else if (key == "family") {
    out.family = value;
  } else if (key == "origin") {
    out.origin = value;
  } else if (key == "author") {
    out.author = value;
  } else if (key == "reviewer") {
    out.reviewer = value;
  } else if (key == "reason") {
    out.reason = value;
  }
}

double wilson(size_t count, size_t total, double sign) {
  if (total == 0)
    return 0.0;
  constexpr double z = 1.959963984540054; // 95% two-sided
  const double n = static_cast<double>(total);
  const double p = static_cast<double>(count) / n;
  const double denominator = 1.0 + z * z / n;
  const double center = p + z * z / (2.0 * n);
  const double half = z * std::sqrt(p * (1.0 - p) / n + z * z / (4.0 * n * n));
  return std::clamp((center + sign * half) / denominator, 0.0, 1.0);
}

std::string percent(const Proportion& p) {
  if (!p.valid())
    return "N/A";
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(2) << p.value() * 100.0 << "%";
  return out.str();
}

} // namespace

CorpusLabel loadExpected(const std::string& sourcePath) {
  const std::string labelPath = sourcePath + ".expected";
  std::error_code ec;
  const bool exists = std::filesystem::exists(labelPath, ec);
  if (ec) {
    return invalidLabel(sourcePath, "cannot stat expected labels: " + labelPath);
  }
  if (!exists)
    return CorpusLabel{sourcePath, {}, {}}; // no labels = good case

  std::ifstream input(core::toFsPath(labelPath));
  if (!input)
    return invalidLabel(sourcePath, "cannot open expected labels: " + labelPath);

  CorpusLabel out;
  out.file = sourcePath;
  std::string text;
  size_t lineNo = 0;
  while (std::getline(input, text)) {
    ++lineNo;
    const size_t comment = text.find('#');
    if (comment != std::string::npos) {
      parseMetadata(text.substr(comment + 1), out);
      if (!out.error.empty())
        return invalidLabel(sourcePath, out.error);
      text.erase(comment);
    }
    text = trim(text);
    if (text.empty())
      continue;

    std::istringstream line(text);
    std::string checker;
    std::string numbers;
    std::string extra;
    bool allow = false;
    bool ok = static_cast<bool>(line >> checker);
    if (ok && checker == "allow") {
      allow = true;
      ok = static_cast<bool>(line >> checker);
    }
    if (!ok || !(line >> numbers) || (line >> extra))
      return invalidLabel(sourcePath, "invalid expected label at line " + std::to_string(lineNo));

    ExpectedDefect defect;
    defect.checker = checker;
    std::istringstream list(numbers);
    std::string number;
    bool first = true;
    while (std::getline(list, number, '|')) {
      int value = 0;
      if (!parseLine(number, value))
        return invalidLabel(sourcePath, "invalid expected line at line " + std::to_string(lineNo));
      if (first)
        defect.line = value;
      else
        defect.altLines.push_back(value);
      first = false;
    }
    (allow ? out.allowed : out.expected).push_back(std::move(defect));
  }
  if (input.bad())
    return invalidLabel(sourcePath, "cannot read expected labels: " + labelPath);
  return out;
}

double Proportion::value() const {
  return total == 0 ? 0.0 : static_cast<double>(count) / static_cast<double>(total);
}

double Proportion::lower() const { return wilson(count, total, -1.0); }

double Proportion::upper() const { return wilson(count, total, 1.0); }

std::string Proportion::text() const {
  if (!valid())
    return "N/A";
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << std::fixed << std::setprecision(2) << value() * 100.0 << "% [" << lower() * 100.0 << ", "
      << upper() * 100.0 << "] (" << count << "/" << total << ")";
  return out.str();
}

std::string CorpusRate::summary() const {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "corpus: expected=" << expected << " detected=" << detected << " missed=" << missed
      << " false_positives=" << falsePositives << " reported=" << reported
      << " detection_rate=" << percent(total.recall()) << " fdr=" << percent(total.fdr())
      << " fpr=" << percent(total.fpr()) << " cases=" << cases << " failed=" << failedCases;
  return out.str();
}

std::string CorpusRate::table() const {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "| checker | pos | neg | TP | FN | FP | TN | Recall [95% CI] | FDR [95% CI] | FPR [95% "
         "CI] "
         "|\n|---|---|---|---|---|---|---|---|---|---|\n";
  auto row = [&](const std::string& name, const CheckerStats& s) {
    out << "| " << name << " | " << s.positiveCases << " | " << s.negativeCases << " | " << s.tp
        << " | " << s.fn << " | " << s.fp << " | " << s.tn << " | " << s.recall().text() << " | "
        << s.fdr().text() << " | " << s.fpr().text() << " |\n";
  };
  for (const auto& [name, stats] : checkers)
    row(name, stats);
  row("total", total);
  return out.str();
}

CorpusRate evaluateCorpus(const std::vector<CorpusLabel>& labels,
                          const std::vector<AnalysisResult>& results,
                          const std::vector<std::string>& failedFiles) {
  CorpusRate out;
  std::vector<ExpectedEntry> expectedEntries;
  std::vector<ExpectedEntry> allowedEntries;
  for (const CorpusLabel& label : labels) {
    if (!label.error.empty())
      continue; // malformed labels are errors, not expected defects
    const std::string file = normalizeFile(label.file);
    for (const ExpectedDefect& expected : label.expected) {
      if (expected.checker.empty() || expected.line <= 0)
        continue;
      expectedEntries.push_back({file, expected.checker, expected.line, expected.altLines});
    }
    for (const ExpectedDefect& allowed : label.allowed)
      allowedEntries.push_back({file, allowed.checker, allowed.line, allowed.altLines});
  }
  std::sort(expectedEntries.begin(), expectedEntries.end(),
            [](const ExpectedEntry& a, const ExpectedEntry& b) {
              return std::tie(a.file, a.checker, a.line) < std::tie(b.file, b.checker, b.line);
            });

  std::vector<ActualEntry> actualEntries;
  for (const AnalysisResult& result : results) {
    for (const Defect& defect : result.defects) {
      ActualEntry entry;
      entry.file = normalizeFile(defect.location.file.empty() ? result.file : defect.location.file);
      entry.checker = defect.checker.id;
      entry.line = defect.location.line;
      entry.function = defect.function.empty() ? result.function : defect.function;
      entry.json = defectToJson(defect);
      actualEntries.push_back(std::move(entry));
    }
  }
  std::sort(actualEntries.begin(), actualEntries.end(),
            [](const ActualEntry& a, const ActualEntry& b) {
              return std::tie(a.file, a.checker, a.line, a.function, a.json) <
                     std::tie(b.file, b.checker, b.line, b.function, b.json);
            });

  for (const ExpectedEntry& expected : expectedEntries) {
    ++out.expected;
    auto match = std::find_if(actualEntries.begin(), actualEntries.end(), [&](const auto& actual) {
      return !actual.matched && actual.checker == expected.checker &&
             expected.accepts(actual.line) && sameFile(expected.file, actual.file);
    });
    if (match == actualEntries.end()) {
      ++out.missed;
      ++out.checkers[expected.checker].fn;
      out.missedKeys.push_back(expected.file + ":" + expected.checker + ":" +
                               std::to_string(expected.line));
      continue;
    }
    match->matched = true;
    ++out.detected;
    ++out.checkers[expected.checker].tp;
  }
  for (ActualEntry& actual : actualEntries) {
    if (actual.matched) {
      ++out.reported;
      continue;
    }
    actual.allowed =
        std::any_of(allowedEntries.begin(), allowedEntries.end(), [&](const ExpectedEntry& entry) {
          return entry.checker == actual.checker && entry.accepts(actual.line) &&
                 sameFile(entry.file, actual.file);
        });
    if (actual.allowed)
      continue;
    ++out.reported;
    ++out.falsePositives;
    ++out.checkers[actual.checker].fp;
  }

  for (const CorpusLabel& label : labels) {
    ++out.cases;
    const bool failed = !label.error.empty() || std::any_of(failedFiles.begin(), failedFiles.end(),
                                                            [&](const std::string& file) {
                                                              return sameFile(label.file, file);
                                                            });
    if (failed)
      ++out.failedCases;
    if (label.target.empty())
      continue;
    CheckerStats& stats = out.checkers[label.target];
    if (label.positive) {
      ++stats.positiveCases;
      continue;
    }
    ++stats.negativeCases;
    if (failed)
      continue;
    const bool reportedByTarget =
        std::any_of(actualEntries.begin(), actualEntries.end(), [&](const ActualEntry& actual) {
          return !actual.matched && !actual.allowed && actual.checker == label.target &&
                 sameFile(label.file, actual.file);
        });
    ++(reportedByTarget ? stats.pairFp : stats.tn);
  }

  for (const auto& [name, s] : out.checkers) {
    out.total.tp += s.tp;
    out.total.fn += s.fn;
    out.total.fp += s.fp;
    out.total.pairFp += s.pairFp;
    out.total.tn += s.tn;
    out.total.positiveCases += s.positiveCases;
    out.total.negativeCases += s.negativeCases;
  }
  std::sort(out.missedKeys.begin(), out.missedKeys.end());
  return out;
}

CorpusResult runCorpus(const backend::ParallelOptions& options, const CheckerRegistry& registry,
                       const DriverOptions& driverOptions) {
  CorpusResult out;
  auto analyzed = backend::parallelAnalyzeDir(options, registry, driverOptions);
  out.results = std::move(analyzed.results);
  out.errors = std::move(analyzed.errors);
  out.functionsAnalyzed = analyzed.functionsAnalyzed;
  out.budgetExhausted = analyzed.budgetExhausted;
  out.error = analyzed.error;

  capture::ScanOptions scan;
  scan.dir = options.dir;
  scan.extensions = options.extensions;
  auto scanned = capture::scanDir(scan);
  for (const capture::ScanEntry& entry : scanned.entries) {
    if (!entry.tu)
      continue;
    CorpusLabel label = loadExpected(entry.path);
    if (!label.error.empty()) {
      out.errors.push_back({label.file, label.error});
      if (out.error.empty())
        out.error = label.error;
    }
    out.labels.push_back(std::move(label));
  }
  std::vector<std::string> failed;
  failed.reserve(out.errors.size());
  for (const backend::ParallelError& e : out.errors)
    failed.push_back(e.path);
  out.rate = evaluateCorpus(out.labels, out.results, failed);
  return out;
}

} // namespace kagami::analysis
