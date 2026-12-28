// src/kagami/backend/incremental.cpp — Backend.Incremental (T-53).

#include "backend/incremental.h"

#include "backend/fingerprint.h"

#include <sqlite3.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include <utility>

namespace kagami::backend {

namespace {

std::string columnText(sqlite3_stmt* stmt, int column) {
  const unsigned char* text = sqlite3_column_text(stmt, column);
  if (!text)
    return "";
  return reinterpret_cast<const char*>(text);
}

void setDbError(sqlite3* db, const std::string& prefix, std::string& error) {
  error = prefix + (db ? sqlite3_errmsg(db) : "unknown SQLite error");
}

bool bindText(sqlite3_stmt* stmt, int index, const std::string& value, sqlite3* db,
              std::string& error) {
  const int rc = sqlite3_bind_text(stmt, index, value.c_str(), static_cast<int>(value.size()),
                                   SQLITE_TRANSIENT);
  if (rc != SQLITE_OK) {
    setDbError(db, "bind failed: ", error);
    return false;
  }
  return true;
}

std::string normalizePath(std::string path) {
  std::replace(path.begin(), path.end(), '\\', '/');
  while (path.rfind("./", 0) == 0)
    path = path.substr(2);
  return path;
}

std::string languageFor(const std::string& path) {
  const std::string ext = std::filesystem::path(path).extension().string();
  if (ext == ".c")
    return "c";
  if (ext == ".cpp" || ext == ".cc" || ext == ".cxx")
    return "c++";
  return "";
}

std::string makeCuId(const std::string& snapshotId, const std::string& sourcePath) {
  return "cu-" + sha1Hex(snapshotId + "\n" + sourcePath).substr(0, 16);
}

} // namespace

bool Store::insertCompilationUnit(const CompilationUnitRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT OR REPLACE INTO compilation_unit(id,snapshot_id,source_path,language,std,"
      "command,content_hash,diag_json) VALUES(?,?,?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "prepare failed: ", error);
    return false;
  }
  const bool bound = bindText(stmt, 1, record.id, db_, error) &&
                     bindText(stmt, 2, record.snapshotId, db_, error) &&
                     bindText(stmt, 3, record.sourcePath, db_, error) &&
                     bindText(stmt, 4, record.language, db_, error) &&
                     bindText(stmt, 5, record.standard, db_, error) &&
                     bindText(stmt, 6, record.command, db_, error) &&
                     bindText(stmt, 7, record.contentHash, db_, error) &&
                     bindText(stmt, 8, record.diagJson, db_, error);
  bool ok = false;
  if (bound) {
    const int rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE)
      ok = true;
    else
      setDbError(db_, "step failed: ", error);
  }
  sqlite3_finalize(stmt);
  if (!ok && error.empty())
    error = "insert compilation unit failed";
  return ok;
}

std::vector<CompilationUnitRecord> Store::listCompilationUnits(const std::string& snapshotId) {
  std::vector<CompilationUnitRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  sqlite3_stmt* stmt = nullptr;
  const bool filtered = !snapshotId.empty();
  const char* sql =
      filtered ? "SELECT id,snapshot_id,source_path,language,std,command,content_hash,diag_json "
                 "FROM compilation_unit WHERE snapshot_id=? ORDER BY source_path,id"
               : "SELECT id,snapshot_id,source_path,language,std,command,content_hash,diag_json "
                 "FROM compilation_unit ORDER BY source_path,id";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "list prepare failed: ", error);
    return rows;
  }
  if (filtered && !bindText(stmt, 1, snapshotId, db_, error)) {
    sqlite3_finalize(stmt);
    return rows;
  }
  int rc = SQLITE_OK;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    CompilationUnitRecord record;
    record.id = columnText(stmt, 0);
    record.snapshotId = columnText(stmt, 1);
    record.sourcePath = columnText(stmt, 2);
    record.language = columnText(stmt, 3);
    record.standard = columnText(stmt, 4);
    record.command = columnText(stmt, 5);
    record.contentHash = columnText(stmt, 6);
    record.diagJson = columnText(stmt, 7);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list step failed: ", error);
  sqlite3_finalize(stmt);
  return rows;
}

IncrementalResult incrementalScan(Store& store, const IncrementalOptions& options) {
  IncrementalResult result;
  store.error.clear();
  capture::ScanOptions scanOptions;
  scanOptions.dir = options.dir;
  scanOptions.extensions = options.extensions;
  auto scanned = capture::scanDir(scanOptions);
  std::vector<std::string> paths;
  for (const capture::ScanEntry& entry : scanned.entries) {
    if (entry.tu)
      paths.push_back(entry.path);
  }
  std::sort(paths.begin(), paths.end());
  if (paths.empty()) {
    result.error = "no TU entries";
    return result;
  }

  auto rows = store.listCompilationUnits(options.snapshotId);
  if (!store.error.empty()) {
    result.error = store.error;
    return result;
  }
  std::map<std::string, CompilationUnitRecord> existing;
  for (const CompilationUnitRecord& row : rows) {
    const std::string key = normalizePath(row.sourcePath);
    if (existing.find(key) == existing.end())
      existing[key] = row;
  }

  // Compilation units need their snapshot row (foreign key).
  if (!store.ensureSnapshot(options.snapshotId)) {
    result.error = store.error;
    return result;
  }

  for (const std::string& path : paths) {
    const std::string normalized = normalizePath(path);
    std::ifstream in(path, std::ios::binary);
    if (!in) {
      result.error = "cannot read " + path;
      return result;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string content = buffer.str();
    const std::string hash = sha1Hex(content);
    auto previous = existing.find(normalized);
    if (previous != existing.end() && previous->second.contentHash == hash) {
      result.unchanged.push_back(normalized);
      continue;
    }

    result.changed.push_back(normalized);
    CompilationUnitRecord record;
    record.id = makeCuId(options.snapshotId, normalized);
    record.snapshotId = options.snapshotId;
    record.sourcePath = normalized;
    record.language = languageFor(path);
    record.contentHash = hash;
    record.diagJson = "[]";
    if (!store.insertCompilationUnit(record)) {
      result.error = store.error;
      return result;
    }
    existing[normalized] = record;
  }
  std::sort(result.changed.begin(), result.changed.end());
  std::sort(result.unchanged.begin(), result.unchanged.end());
  return result;
}

} // namespace kagami::backend
