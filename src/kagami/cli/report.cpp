// src/kagami/cli/report.cpp — report / snapshot / diff CLI (T-60).

#include "cli/report.h"

#include "core/path.h"

#include "report/html.h"
#include "report/json.h"
#include "report/sarif.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace kagami::cli {

namespace {

std::string jsonString(const std::string& value) {
  static const char hex[] = "0123456789abcdef";
  std::string out = "\"";
  for (unsigned char c : value) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[(c >> 4) & 0xf];
        out += hex[c & 0xf];
      } else {
        out += static_cast<char>(c);
      }
      break;
    }
  }
  out += '"';
  return out;
}

void rawField(std::string& body, const std::string& key, const std::string& raw, bool& first) {
  if (!first)
    body += ',';
  first = false;
  body += jsonString(key) + ":" + raw;
}

void stringField(std::string& body, const std::string& key, const std::string& value, bool& first) {
  rawField(body, key, jsonString(value), first);
}

void intField(std::string& body, const std::string& key, long long value, bool& first) {
  rawField(body, key, std::to_string(value), first);
}

std::string jsonArray(const std::vector<std::string>& elements) {
  std::string out = "[";
  for (size_t i = 0; i < elements.size(); ++i) {
    if (i)
      out += ',';
    out += elements[i];
  }
  out += ']';
  return out;
}

std::string snapshotJson(const backend::SnapshotRecord& row) {
  std::string body;
  bool first = true;
  stringField(body, "id", row.id, first);
  stringField(body, "project", row.project, first);
  stringField(body, "createdAt", row.createdAt, first);
  stringField(body, "captureHash", row.captureHash, first);
  stringField(body, "toolchain", row.toolchain, first);
  stringField(body, "statsJson", row.statsJson, first);
  return "{" + body + "}";
}

std::string defectJson(const backend::DefectRecord& row) {
  std::string body;
  bool first = true;
  stringField(body, "id", row.id, first);
  stringField(body, "snapshotId", row.snapshotId, first);
  stringField(body, "fingerprint", row.fingerprint, first);
  stringField(body, "checkerId", row.checkerId, first);
  intField(body, "integrity", row.integrity, first);
  stringField(body, "impact", row.impact, first);
  stringField(body, "state", row.state, first);
  stringField(body, "firstSnapshotId", row.firstSnapshotId, first);
  stringField(body, "lastSnapshotId", row.lastSnapshotId, first);
  intField(body, "occurrenceCount", row.occurrenceCount, first);
  return "{" + body + "}";
}

/// The diff groups in output order.
std::vector<std::pair<const char*, const std::vector<backend::DefectRecord>*>>
diffGroups(const backend::SnapshotDiff& diff) {
  return {{"added", &diff.added},
          {"fixed", &diff.fixed},
          {"unchanged", &diff.unchanged},
          {"unknown", &diff.unknown}};
}

std::string diffJson(const backend::SnapshotDiff& diff) {
  std::string body;
  bool first = true;
  for (const auto& [name, rows] : diffGroups(diff)) {
    std::vector<std::string> documents;
    for (const backend::DefectRecord& row : *rows)
      documents.push_back(defectJson(row));
    rawField(body, name, jsonArray(documents), first);
  }
  return "{" + body + "}";
}

std::string diffTable(const backend::SnapshotDiff& diff) {
  std::string out;
  for (const auto& [name, rows] : diffGroups(diff)) {
    out += std::string(name) + ": " + std::to_string(rows->size()) + "\n";
    for (const backend::DefectRecord& row : *rows)
      out +=
          std::string(name) + "\t" + row.id + "\t" + row.fingerprint + "\t" + row.checkerId + "\n";
  }
  return out;
}

std::string sqlLiteral(const std::string& value) {
  std::string out = "'";
  for (char c : value) {
    if (c == '\'')
      out += "''";
    else
      out += c;
  }
  out += "'";
  return out;
}

bool deleteSnapshot(backend::Store& store, const std::string& id) {
  store.error.clear();
  auto rows = store.listSnapshots();
  if (!store.error.empty())
    return false;
  const bool found =
      std::any_of(rows.begin(), rows.end(), [&](const auto& row) { return row.id == id; });
  if (!found) {
    store.error = "snapshot not found: " + id;
    return false;
  }
  if (!store.execute("BEGIN IMMEDIATE"))
    return false;
  auto rollback = [&store]() {
    const std::string saved = store.error;
    store.execute("ROLLBACK");
    store.error = saved;
  };
  const std::string literal = sqlLiteral(id);
  const std::string deleteDefects = "DELETE FROM defect WHERE snapshot_id=" + literal;
  if (!store.execute(deleteDefects.c_str())) {
    rollback();
    return false;
  }
  const std::string deleteSnapshotRow = "DELETE FROM snapshot WHERE id=" + literal;
  if (!store.execute(deleteSnapshotRow.c_str())) {
    rollback();
    return false;
  }
  if (!store.execute("COMMIT")) {
    rollback();
    return false;
  }
  store.error.clear();
  return true;
}

bool writeText(const std::string& path, const std::string& text, std::string& error) {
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
  out << text;
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  return true;
}

/// "latest" names the newest analyzed snapshot; other ids are kept.
std::string resolveId(backend::Store& store, const std::string& id) {
  if (id != "latest")
    return id;
  const std::string latest = store.latestSnapshotId();
  return latest.empty() ? id : latest;
}

bool hasSnapshot(const std::vector<backend::SnapshotRecord>& rows, const std::string& id) {
  return std::any_of(rows.begin(), rows.end(), [&](const auto& row) { return row.id == id; });
}

} // namespace

ReportCliResult report(backend::Store& store, const ReportCliOptions& options) {
  ReportCliResult out;
  if (options.minIntegrity < 1 || options.minIntegrity > 4) {
    out.exitCode = 3;
    out.error = "min-integrity must be in 1..4";
    return out;
  }
  if (options.format != "json" && options.format != "html" && options.format != "sarif") {
    out.exitCode = 3;
    out.error = "unknown report format: " + options.format;
    return out;
  }

  kagami::report::ReportOptions reportOptions;
  reportOptions.minIntegrity = options.minIntegrity;
  store.error.clear();
  reportOptions.snapshotId =
      resolveId(store, options.snapshotId.empty() ? "latest" : options.snapshotId);
  const auto snapshots = store.listSnapshots();
  if (!store.error.empty()) {
    out.exitCode = 2;
    out.error = store.error;
    return out;
  }
  if (store.isCapturedOnly(reportOptions.snapshotId)) {
    out.exitCode = 3;
    out.error = "snapshot is captured but not analyzed: " + reportOptions.snapshotId;
    return out;
  }
  if (!hasSnapshot(snapshots, reportOptions.snapshotId)) {
    out.exitCode = 3;
    out.error = reportOptions.snapshotId == "latest"
                    ? std::string("no snapshot in the database; run `kagami analyze` first")
                    : "snapshot not found: " + reportOptions.snapshotId;
    return out;
  }
  auto report = kagami::report::makeReport(store, reportOptions);
  out.defectsReported = report.defectsReported;
  out.defectsFiltered = report.defectsFiltered;
  if (!report.error.empty()) {
    out.exitCode = 2;
    out.error = report.error;
    return out;
  }

  if (options.out.empty()) {
    if (options.format == "json") {
      out.output = kagami::report::reportToJson(report);
    } else if (options.format == "html") {
      kagami::report::HtmlOptions htmlOptions;
      auto html = kagami::report::htmlToHtml(report, htmlOptions);
      if (!html.error.empty()) {
        out.exitCode = 2;
        out.error = html.error;
        return out;
      }
      out.output = std::move(html.html);
    } else {
      kagami::report::SarifOptions sarifOptions;
      auto sarif = kagami::report::sarifToJson(report, sarifOptions);
      if (!sarif.error.empty()) {
        out.exitCode = 2;
        out.error = sarif.error;
        return out;
      }
      out.output = std::move(sarif.json);
    }
    return out;
  }

  std::string saveError;
  bool saved = false;
  if (options.format == "json") {
    saved = kagami::report::saveReport(options.out, report, saveError);
  } else if (options.format == "html") {
    kagami::report::HtmlOptions htmlOptions;
    saved = kagami::report::saveHtml(options.out, report, htmlOptions, saveError);
  } else {
    kagami::report::SarifOptions sarifOptions;
    saved = kagami::report::saveSarif(options.out, report, sarifOptions, saveError);
  }
  if (!saved) {
    out.exitCode = 2;
    out.error = saveError;
    return out;
  }
  out.reportPath = options.out;
  return out;
}

SnapshotCliResult snapshot(backend::Store& store, const SnapshotCliOptions& options) {
  SnapshotCliResult out;
  if (options.command == "list") {
    store.error.clear();
    auto rows = store.listSnapshots();
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    if (options.limit > 0 && options.limit < rows.size())
      rows.resize(options.limit);
    if (options.json) {
      std::vector<std::string> documents;
      for (const backend::SnapshotRecord& row : rows)
        documents.push_back(snapshotJson(row));
      out.output = jsonArray(documents);
      return out;
    }
    out.output = "snapshots: " + std::to_string(rows.size()) + "\n";
    for (const backend::SnapshotRecord& row : rows)
      out.output += row.id + "\t" + row.project + "\t" + row.createdAt + "\n";
    return out;
  }

  if (options.command == "show") {
    if (options.id.empty()) {
      out.exitCode = 3;
      out.error = "snapshot id required";
      return out;
    }
    store.error.clear();
    auto rows = store.listSnapshots();
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    const std::string id = resolveId(store, options.id);
    for (const backend::SnapshotRecord& row : rows) {
      if (row.id != id)
        continue;
      if (options.json)
        out.output = snapshotJson(row);
      else
        out.output = row.id + "\t" + row.project + "\t" + row.createdAt + "\n";
      return out;
    }
    out.exitCode = 3;
    out.error = "snapshot not found: " + options.id;
    return out;
  }

  if (options.command == "delete") {
    if (options.ids.empty()) {
      out.exitCode = 3;
      out.error = "snapshot id required";
      return out;
    }
    std::vector<std::string> ids;
    for (const std::string& id : options.ids)
      ids.push_back(resolveId(store, id));
    store.error.clear();
    const auto rows = store.listSnapshots();
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    for (const std::string& id : ids) { // all or nothing
      if (!hasSnapshot(rows, id)) {
        out.exitCode = 3;
        out.error = "snapshot not found: " + id;
        return out;
      }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    for (const std::string& id : ids) {
      if (!deleteSnapshot(store, id)) {
        out.exitCode = 2;
        out.error = store.error;
        return out;
      }
      out.output += "deleted " + id + "\n";
    }
    return out;
  }

  if (options.command == "export") {
    if (options.id.empty() || options.out.empty()) {
      out.exitCode = 3;
      out.error = "snapshot id and output path required";
      return out;
    }
    store.error.clear();
    auto rows = store.listSnapshots();
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    const std::string id = resolveId(store, options.id);
    if (!hasSnapshot(rows, id)) {
      out.exitCode = 3;
      out.error = "snapshot not found: " + options.id;
      return out;
    }
    kagami::report::ReportOptions reportOptions;
    reportOptions.snapshotId = id;
    auto report = kagami::report::makeReport(store, reportOptions);
    if (!report.error.empty()) {
      out.exitCode = 2;
      out.error = report.error;
      return out;
    }
    std::string saveError;
    if (!kagami::report::saveReport(options.out, report, saveError)) {
      out.exitCode = 2;
      out.error = saveError;
      return out;
    }
    out.reportPath = options.out;
    return out;
  }

  out.exitCode = 3;
  out.error = "unknown snapshot command: " + options.command;
  return out;
}

DiffCliResult diff(backend::Store& store, const DiffCliOptions& options) {
  DiffCliResult out;
  if (options.base.empty() || options.target.empty()) {
    out.exitCode = 3;
    out.error = "diff requires BASE...TARGET";
    return out;
  }
  if (options.format != "table" && options.format != "json") {
    out.exitCode = 3;
    out.error = "unknown diff format: " + options.format;
    return out;
  }

  store.error.clear();
  auto compared = backend::compareSnapshots(store, resolveId(store, options.base),
                                            resolveId(store, options.target));
  if (!compared.error.empty()) {
    out.exitCode = compared.error.rfind("snapshot not found", 0) == 0 ||
                           compared.error.rfind("snapshot is captured", 0) == 0
                       ? 3
                       : 2;
    out.error = compared.error;
    return out;
  }
  const std::string text = options.format == "json" ? diffJson(compared) : diffTable(compared);
  if (options.out.empty()) {
    out.output = text;
    return out;
  }
  std::string saveError;
  if (!writeText(options.out, text, saveError)) {
    out.exitCode = 2;
    out.error = saveError;
    return out;
  }
  out.outPath = options.out;
  return out;
}

} // namespace kagami::cli
