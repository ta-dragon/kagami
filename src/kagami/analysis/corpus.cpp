// src/kagami/analysis/corpus.cpp — labeled corpus runner (T-69).
//
// Spec trace: docs/spec/05-roadmap.md Phase 1; impl 0003 T-69.
// The sidecar and rate semantics are documented in analysis/corpus.h.

#include "analysis/corpus.h"

#include "core/path.h"

#include "capture/capture.h"

#include <algorithm>
#include <cerrno>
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
};

struct ActualEntry {
  std::string file;
  std::string checker;
  int line = 0;
  std::string function;
  std::string json;
  bool matched = false;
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
    if (comment != std::string::npos)
      text.erase(comment);
    text = trim(text);
    if (text.empty())
      continue;

    std::istringstream line(text);
    std::string checker;
    std::string number;
    std::string extra;
    if (!(line >> checker >> number) || (line >> extra)) {
      out.expected.clear();
      out.error = "invalid expected label at line " + std::to_string(lineNo);
      return out;
    }

    errno = 0;
    char* end = nullptr;
    const long parsed = std::strtol(number.c_str(), &end, 10);
    if (errno == ERANGE || end == number.c_str() || !end || *end != '\0' || parsed <= 0 ||
        parsed > static_cast<long>(std::numeric_limits<int>::max())) {
      out.expected.clear();
      out.error = "invalid expected line at line " + std::to_string(lineNo);
      return out;
    }
    out.expected.push_back({checker, static_cast<int>(parsed)});
  }
  if (input.bad()) {
    out.expected.clear();
    out.error = "cannot read expected labels: " + labelPath;
  }
  return out;
}

double CorpusRate::detectionRate() const {
  if (expected == 0)
    return 0.0;
  return static_cast<double>(detected) / static_cast<double>(expected);
}

double CorpusRate::falsePositiveRate() const {
  if (reported == 0)
    return 0.0;
  return static_cast<double>(falsePositives) / static_cast<double>(reported);
}

std::string CorpusRate::summary() const {
  std::ostringstream out;
  out.imbue(std::locale::classic());
  out << "corpus: expected=" << expected << " detected=" << detected << " missed=" << missed
      << " false_positives=" << falsePositives << " reported=" << reported
      << " detection_rate=" << std::fixed << std::setprecision(2) << detectionRate() * 100.0
      << "% fp_rate=" << falsePositiveRate() * 100.0 << "%";
  return out.str();
}

CorpusRate evaluateCorpus(const std::vector<CorpusLabel>& labels,
                          const std::vector<AnalysisResult>& results) {
  std::vector<ExpectedEntry> expectedEntries;
  for (const CorpusLabel& label : labels) {
    if (!label.error.empty())
      continue; // malformed labels are errors, not expected defects
    for (const ExpectedDefect& expected : label.expected) {
      if (expected.checker.empty() || expected.line <= 0)
        continue;
      expectedEntries.push_back({normalizeFile(label.file), expected.checker, expected.line});
    }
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

  CorpusRate out;
  out.reported = actualEntries.size();
  for (const ExpectedEntry& expected : expectedEntries) {
    ++out.expected;
    size_t match = actualEntries.size();
    for (size_t i = 0; i < actualEntries.size(); ++i) {
      ActualEntry& actual = actualEntries[i];
      if (actual.matched || actual.checker != expected.checker || actual.line != expected.line ||
          !sameFile(expected.file, actual.file))
        continue;
      match = i;
      break;
    }
    if (match == actualEntries.size()) {
      ++out.missed;
      continue;
    }
    actualEntries[match].matched = true;
    ++out.detected;
  }
  for (const ActualEntry& actual : actualEntries) {
    if (!actual.matched)
      ++out.falsePositives;
  }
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
  out.rate = evaluateCorpus(out.labels, out.results);
  return out;
}

} // namespace kagami::analysis
