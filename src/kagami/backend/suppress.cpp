// src/kagami/backend/suppress.cpp — Backend.Suppress (T-52).

#include "backend/suppress.h"

#include <sqlite3.h>

#include <algorithm>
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

bool fileMatches(const SuppressionRule& rule, const std::string& file) {
  if (rule.file.empty())
    return true; // project-wide v0 rule
  return normalizePath(rule.file) == normalizePath(file);
}

bool lineMatches(const SuppressionRule& rule, int line) {
  return rule.line <= 0 || rule.line == line;
}

bool checkerMatches(const SuppressionRule& rule, const std::string& checker) {
  return rule.checker.empty() || rule.checker == checker;
}

} // namespace

std::vector<SuppressionRule> matchingSuppressionRules(const analysis::Defect& defect,
                                                      const std::vector<SuppressionRule>& rules) {
  std::vector<SuppressionRule> matches;
  for (const SuppressionRule& rule : rules) {
    if (fileMatches(rule, defect.location.file) && lineMatches(rule, defect.location.line) &&
        checkerMatches(rule, defect.checker.id))
      matches.push_back(rule);
  }
  std::sort(matches.begin(), matches.end(), [](const auto& a, const auto& b) {
    return std::tie(a.file, a.line, a.checker, a.reason) <
           std::tie(b.file, b.line, b.checker, b.reason);
  });
  return matches;
}

bool isSuppressed(const analysis::Defect& defect, const std::vector<SuppressionRule>& rules,
                  std::string* reason) {
  auto matches = matchingSuppressionRules(defect, rules);
  if (matches.empty())
    return false;
  if (reason)
    *reason = matches.front().reason;
  return true;
}

bool Store::insertSuppression(const SuppressionRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "INSERT INTO suppression(id,project_id,scope_json,checker_filter,reason,"
                    "created_by,expires_at) VALUES(?,?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "prepare failed: ", error);
    return false;
  }
  const bool bound = bindText(stmt, 1, record.id, db_, error) &&
                     bindText(stmt, 2, record.projectId, db_, error) &&
                     bindText(stmt, 3, record.scopeJson, db_, error) &&
                     bindText(stmt, 4, record.checkerFilter, db_, error) &&
                     bindText(stmt, 5, record.reason, db_, error) &&
                     bindText(stmt, 6, record.createdBy, db_, error) &&
                     bindText(stmt, 7, record.expiresAt, db_, error);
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
    error = "insert suppression failed";
  return ok;
}

std::vector<SuppressionRecord> Store::listSuppressions() {
  std::vector<SuppressionRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT id,project_id,scope_json,checker_filter,reason,created_by,expires_at "
                    "FROM suppression ORDER BY id";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "list prepare failed: ", error);
    return rows;
  }
  int rc = SQLITE_OK;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    SuppressionRecord record;
    record.id = columnText(stmt, 0);
    record.projectId = columnText(stmt, 1);
    record.scopeJson = columnText(stmt, 2);
    record.checkerFilter = columnText(stmt, 3);
    record.reason = columnText(stmt, 4);
    record.createdBy = columnText(stmt, 5);
    record.expiresAt = columnText(stmt, 6);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list step failed: ", error);
  sqlite3_finalize(stmt);
  return rows;
}

} // namespace kagami::backend
