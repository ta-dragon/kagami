// src/kagami/dashboard/api.cpp — REST API v0 (T-64).

#include "dashboard/api.h"

#include "cli/triage.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace kagami::dashboard {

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
        out += hex[c >> 4];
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

void boolField(std::string& body, const std::string& key, bool value, bool& first) {
  rawField(body, key, value ? "true" : "false", first);
}

std::string jsonArray(const std::vector<std::string>& documents) {
  std::string out = "[";
  for (size_t i = 0; i < documents.size(); ++i) {
    if (i)
      out += ',';
    out += documents[i];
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

std::string ruleJson(const analysis::CheckerMeta& meta, bool enabled) {
  std::string body;
  bool first = true;
  stringField(body, "id", meta.id, first);
  stringField(body, "name", meta.name, first);
  stringField(body, "kind", analysis::kindToString(meta.kind), first);
  stringField(body, "category", meta.category, first);
  stringField(body, "engine", analysis::engineToString(meta.engine), first);
  intField(body, "integrity", meta.integrity, first);
  stringField(body, "impact", analysis::impactToString(meta.impact), first);
  boolField(body, "defaultEnabled", meta.defaultEnabled, first);
  boolField(body, "enabled", enabled, first);
  return "{" + body + "}";
}

ApiResult failure(int exitCode, int httpStatus, const std::string& error) {
  ApiResult out;
  out.exitCode = exitCode;
  out.httpStatus = httpStatus;
  out.error = error;
  return out;
}

bool validState(const std::string& state) {
  return state == "new" || state == "confirmed" || state == "fp" || state == "fixed" ||
         state == "deferred";
}

bool validImpact(const std::string& impact) {
  return impact == "High" || impact == "Medium" || impact == "Low";
}

ApiResult patchDefect(backend::Store& store, const ApiOptions& options) {
  if (options.id.empty() || options.state.empty())
    return failure(3, 400, "defect id and state required");
  if (!validState(options.state))
    return failure(3, 400, "unknown state: " + options.state);

  cli::TriageOptions triageOptions;
  triageOptions.command = "set";
  triageOptions.selector = options.id;
  triageOptions.state = options.state;
  triageOptions.comment = options.comment;
  triageOptions.expires = options.expires;
  triageOptions.actor = "api";
  auto result = cli::triage(store, triageOptions);
  if (result.exitCode != 0) {
    int status = 500;
    if (result.error.find("defect not found") != std::string::npos)
      status = 404;
    else if (result.exitCode == 3)
      status = 400;
    return failure(result.exitCode, status, result.error);
  }

  store.error.clear();
  auto rows = store.listDefects();
  if (!store.error.empty())
    return failure(2, 500, store.error);
  for (const backend::DefectRecord& row : rows) {
    if (row.id == options.id || row.fingerprint == options.id) {
      ApiResult out;
      out.output = defectJson(row);
      return out;
    }
  }
  return failure(2, 500, "defect not found after triage: " + options.id);
}

bool hasDefectOnlyOptions(const ApiOptions& options) {
  return !options.impact.empty() || !options.state.empty() || !options.checker.empty() ||
         !options.pack.empty() || !options.file.empty() || !options.cwe.empty() ||
         !options.q.empty() || options.offset != 0 || options.limit != 0;
}

void paginateDefects(std::vector<backend::DefectRecord>& rows, size_t offset, size_t limit) {
  if (offset == 0 && limit == 0)
    return; // v0: zero means no paging
  std::vector<backend::DefectRecord> page;
  for (size_t i = offset; i < rows.size(); ++i) {
    if (limit > 0 && page.size() >= limit)
      break;
    page.push_back(std::move(rows[i]));
  }
  rows = std::move(page);
}

ApiResult defects(backend::Store& store, const ApiOptions& options) {
  if (!options.state.empty() && !validState(options.state))
    return failure(3, 400, "unknown state: " + options.state);
  if (!options.impact.empty() && !validImpact(options.impact))
    return failure(3, 400, "unknown impact: " + options.impact);
  if (!options.pack.empty() || !options.file.empty() || !options.cwe.empty() || !options.q.empty())
    return failure(3, 400, "pack/file/cwe/q filters land later");

  store.error.clear();
  auto rows = store.latestOccurrences(store.listDefects());
  if (!store.error.empty())
    return failure(2, 500, store.error);

  std::vector<backend::DefectRecord> filtered;
  for (const backend::DefectRecord& row : rows) {
    if (!options.state.empty() && row.state != options.state)
      continue;
    if (!options.impact.empty() && row.impact != options.impact)
      continue;
    if (!options.checker.empty() && row.checkerId != options.checker)
      continue;
    filtered.push_back(row);
  }
  paginateDefects(filtered, options.offset, options.limit);

  std::vector<std::string> documents;
  for (const backend::DefectRecord& row : filtered)
    documents.push_back(defectJson(row));
  ApiResult out;
  out.output = jsonArray(documents);
  return out;
}

ApiResult snapshots(backend::Store& store, const ApiOptions& options) {
  if (hasDefectOnlyOptions(options))
    return failure(3, 400, "defect filters/paging require /api/defects");
  store.error.clear();
  auto rows = store.listSnapshots();
  if (!store.error.empty())
    return failure(2, 500, store.error);

  std::vector<std::string> documents;
  for (const backend::SnapshotRecord& row : rows)
    documents.push_back(snapshotJson(row));
  ApiResult out;
  out.output = jsonArray(documents);
  return out;
}

ApiResult rules(analysis::CheckerRegistry& registry, const ApiOptions& options) {
  if (hasDefectOnlyOptions(options))
    return failure(3, 400, "defect filters/paging require /api/defects");

  auto enabled = registry.enabled();
  std::vector<std::string> documents;
  for (analysis::Checker* checker : registry.all()) {
    if (!checker)
      return failure(2, 500, "null checker in registry");
    const analysis::CheckerMeta& meta = checker->meta();
    const bool on = std::find(enabled.begin(), enabled.end(), checker) != enabled.end();
    documents.push_back(ruleJson(meta, on));
  }
  ApiResult out;
  out.output = jsonArray(documents);
  return out;
}

} // namespace

ApiResult api(backend::Store& store, analysis::CheckerRegistry& registry,
              const ApiOptions& options) {
  if (options.path.empty())
    return failure(3, 400, "api path required");
  if (options.method == "PATCH") {
    const std::string prefix = "/api/defects/";
    if (options.path.rfind(prefix, 0) == 0) {
      if (options.path.size() <= prefix.size())
        return failure(3, 400, "defect id required");
      ApiOptions patch = options;
      patch.id = options.path.substr(prefix.size());
      return patchDefect(store, patch);
    }
    return failure(3, 404, "unknown API path: " + options.path);
  }
  if (options.method != "GET")
    return failure(3, 400, "only GET is supported in v0");
  if (options.path == "/api/defects")
    return defects(store, options);
  if (options.path == "/api/snapshots")
    return snapshots(store, options);
  if (options.path == "/api/rules")
    return rules(registry, options);
  return failure(3, 404, "unknown API path: " + options.path);
}

} // namespace kagami::dashboard
