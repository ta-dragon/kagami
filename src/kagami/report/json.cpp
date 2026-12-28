// src/kagami/report/json.cpp — Report.JSON (T-56).

#include "report/json.h"

#include "core/path.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace kagami::report {

namespace {

bool validOptions(const ReportOptions& options, Report& out) {
  if (options.minIntegrity >= 1 && options.minIntegrity <= 4)
    return true;
  out.error = "min-integrity must be in 1..4";
  return false;
}

analysis::Impact impactFromString(const std::string& impact) {
  if (impact == "High")
    return analysis::Impact::High;
  if (impact == "Low")
    return analysis::Impact::Low;
  return analysis::Impact::Medium;
}

analysis::Defect defectFromRecord(const backend::DefectRecord& row) {
  analysis::Defect defect;
  defect.id = row.id;
  defect.fingerprint = row.fingerprint;
  defect.checker.id = row.checkerId;
  defect.integrity = row.integrity;
  defect.impact = impactFromString(row.impact);
  defect.state = analysis::stringToState(row.state);
  defect.firstSnapshot = row.firstSnapshotId;
  defect.lastSnapshot = row.lastSnapshotId;
  defect.occurrenceCount = row.occurrenceCount;
  // v0 Store rows do not yet contain function/location/events/notes.
  return defect;
}

void canonicalize(Report& report) {
  // Full JSON is a deterministic tie-breaker for equal (file,function)
  // keys. Exact JSON duplicates are indistinguishable in the output.
  std::stable_sort(report.results.begin(), report.results.end(),
                   [](const analysis::AnalysisResult& a, const analysis::AnalysisResult& b) {
                     if (a.file != b.file)
                       return a.file < b.file;
                     if (a.function != b.function)
                       return a.function < b.function;
                     return analysis::resultToJson(a) < analysis::resultToJson(b);
                   });
  for (analysis::AnalysisResult& result : report.results) {
    std::stable_sort(result.defects.begin(), result.defects.end(),
                     [](const analysis::Defect& a, const analysis::Defect& b) {
                       return analysis::defectToJson(a) < analysis::defectToJson(b);
                     });
  }
}

std::string quoted(const std::string& value) {
  static const char hex[] = "0123456789abcdef";
  std::string out = "\"";
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      out += "\\u00";
      out += hex[c >> 4];
      out += hex[c & 0xf];
    } else {
      out += static_cast<char>(c);
    }
  }
  return out + "\"";
}

std::string tuRowJson(const core::TuRecord& tu) {
  std::string out = "{\n\"function\": \"\",\n\"file\": " + quoted(tu.file) +
                    ",\n\"defects\": [],\n\"status\": " + quoted(core::tuStatusName(tu.status)) +
                    ",\n\"diagnostics\": [";
  for (size_t i = 0; i < tu.diagnostics.size(); ++i) {
    const core::TuDiagnostic& d = tu.diagnostics[i];
    out += i ? ",\n  " : "\n  ";
    out += "{\"severity\": " + quoted(d.severity) + ", \"file\": " + quoted(d.file) +
           ", \"line\": " + std::to_string(d.line) + ", \"column\": " + std::to_string(d.column) +
           ", \"message\": " + quoted(d.message) + "}";
  }
  return out + "]\n}";
}

} // namespace

void canonicalizeReport(Report& report) { canonicalize(report); }

Report makeReport(const std::vector<analysis::AnalysisResult>& input,
                  const ReportOptions& options) {
  Report out;
  if (!validOptions(options, out))
    return out;

  for (const analysis::AnalysisResult& source : input) {
    analysis::AnalysisResult result;
    result.function = source.function;
    result.file = source.file;
    for (const analysis::Defect& defect : source.defects) {
      if (defect.integrity < options.minIntegrity) {
        ++out.defectsFiltered;
        continue;
      }
      ++out.defectsReported;
      result.defects.push_back(defect);
    }
    // Keep empty function results: T-03's empty AnalysisResult contract.
    out.results.push_back(std::move(result));
  }
  canonicalizeReport(out);
  return out;
}

Report makeReport(backend::Store& store, const ReportOptions& options) {
  Report out;
  if (!validOptions(options, out))
    return out;

  store.error.clear();
  auto rows = store.listDefects(options.snapshotId);
  if (!store.error.empty()) {
    out.error = store.error;
    return out;
  }

  analysis::AnalysisResult flat;
  for (const backend::DefectRecord& row : rows) {
    analysis::Defect defect = defectFromRecord(row);
    if (defect.integrity < options.minIntegrity) {
      ++out.defectsFiltered;
      continue;
    }
    ++out.defectsReported;
    flat.defects.push_back(std::move(defect));
  }
  if (!rows.empty())
    out.results.push_back(std::move(flat)); // one flat Store subset result
  canonicalizeReport(out);
  return out;
}

std::string reportToJson(const Report& report) {
  if (!report.error.empty())
    return "";
  std::vector<std::string> rows;
  for (const analysis::AnalysisResult& result : report.results) {
    if (!result.defects.empty()) // T-81: clean functions are only counted
      rows.push_back(analysis::resultToJson(result));
  }
  for (const core::TuRecord& tu : report.incompleteTus)
    rows.push_back(tuRowJson(tu));
  if (rows.empty())
    return "[]";

  std::string out = "[\n";
  for (size_t i = 0; i < rows.size(); ++i) {
    out += "  " + rows[i];
    if (i + 1 < rows.size())
      out += ",";
    out += "\n";
  }
  out += "]";
  return out;
}

bool saveReport(const std::string& path, const Report& report, std::string& error) {
  error.clear();
  if (!report.error.empty()) {
    error = report.error;
    return false;
  }
  const std::string json = reportToJson(report);
  const std::filesystem::path output = core::toFsPath(path);
  std::error_code ec;
  if (output.has_parent_path()) {
    std::filesystem::create_directories(output.parent_path(), ec);
    if (ec) {
      error = "cannot create report directory: " + ec.message();
      return false;
    }
  }
  std::ofstream out(output, std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  out << json;
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  return true;
}

} // namespace kagami::report
