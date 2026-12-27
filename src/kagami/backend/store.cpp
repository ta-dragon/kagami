// src/kagami/backend/store.cpp — Backend.Store (T-49).

#include "backend/store.h"

#include <sqlite3.h>

#include <cstring>
#include <utility>

namespace kagami::backend {

namespace {

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS snapshot(
  id TEXT PRIMARY KEY,
  project TEXT,
  created_at TEXT,
  capture_hash TEXT,
  toolchain TEXT,
  stats_json TEXT
);
CREATE TABLE IF NOT EXISTS compilation_unit(
  id TEXT PRIMARY KEY,
  snapshot_id TEXT,
  source_path TEXT,
  language TEXT,
  std TEXT,
  command TEXT,
  content_hash TEXT,
  diag_json TEXT
);
CREATE TABLE IF NOT EXISTS "function"(
  id TEXT PRIMARY KEY,
  cu_id TEXT,
  mangled_name TEXT,
  demangled_name TEXT,
  loc_start TEXT,
  loc_end TEXT,
  summary_blob BLOB
);
CREATE TABLE IF NOT EXISTS defect(
  id TEXT PRIMARY KEY,
  snapshot_id TEXT,
  fingerprint TEXT,
  checker_id TEXT,
  integrity INTEGER,
  impact TEXT,
  state TEXT,
  first_snapshot_id TEXT,
  last_snapshot_id TEXT,
  occurrence_count INTEGER
);
CREATE TABLE IF NOT EXISTS defect_event(
  id TEXT PRIMARY KEY,
  defect_id TEXT,
  seq INTEGER,
  kind TEXT,
  symbol_ref TEXT,
  value_repr TEXT,
  cu_id TEXT,
  loc TEXT
);
CREATE TABLE IF NOT EXISTS defect_location(
  defect_id TEXT,
  cu_id TEXT,
  loc_start TEXT,
  loc_end TEXT,
  role TEXT
);
CREATE TABLE IF NOT EXISTS rule(
  rule_id TEXT PRIMARY KEY,
  pack_id TEXT,
  checker_id TEXT,
  standard TEXT,
  rule_no TEXT,
  kind TEXT,
  severity TEXT,
  taxonomy_json TEXT
);
CREATE TABLE IF NOT EXISTS suppression(
  id TEXT PRIMARY KEY,
  project_id TEXT,
  scope_json TEXT,
  checker_filter TEXT,
  reason TEXT,
  created_by TEXT,
  expires_at TEXT
);
CREATE TABLE IF NOT EXISTS triage_log(
  id TEXT PRIMARY KEY,
  defect_id TEXT,
  from_state TEXT,
  to_state TEXT,
  actor TEXT,
  comment TEXT,
  at TEXT
);
CREATE TABLE IF NOT EXISTS baseline(
  id TEXT PRIMARY KEY,
  project_id TEXT,
  snapshot_id TEXT,
  created_at TEXT,
  name TEXT
);
CREATE TABLE IF NOT EXISTS metric(
  id TEXT PRIMARY KEY,
  snapshot_id TEXT,
  scope_json TEXT,
  kind TEXT,
  value REAL
);
)SQL";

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

bool stepInsert(sqlite3_stmt* stmt, sqlite3* db, std::string& error) {
  const int rc = sqlite3_step(stmt);
  if (rc == SQLITE_DONE)
    return true;
  setDbError(db, "step failed: ", error);
  return false;
}

} // namespace

Store::Store() {}

Store::~Store() { close(); }

bool Store::open(const std::string& path) {
  close();
  sqlite3* db = nullptr;
  const int rc = sqlite3_open(path.c_str(), &db);
  if (rc != SQLITE_OK) {
    setDbError(db, "open failed: ", error);
    if (db)
      sqlite3_close(db);
    db_ = nullptr;
    return false;
  }
  db_ = db;
  char* message = nullptr;
  const int schemaRc = sqlite3_exec(db_, kSchema, nullptr, nullptr, &message);
  if (message)
    sqlite3_free(message);
  if (schemaRc != SQLITE_OK) {
    setDbError(db_, "schema failed: ", error);
    return false;
  }
  error.clear();
  return true;
}

void Store::close() {
  if (db_) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

bool Store::insertSnapshot(const SnapshotRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "INSERT INTO snapshot(id,project,created_at,capture_hash,toolchain,stats_json) "
                    "VALUES(?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "prepare failed: ", error);
    return false;
  }
  const bool bound = bindText(stmt, 1, record.id, db_, error) &&
                     bindText(stmt, 2, record.project, db_, error) &&
                     bindText(stmt, 3, record.createdAt, db_, error) &&
                     bindText(stmt, 4, record.captureHash, db_, error) &&
                     bindText(stmt, 5, record.toolchain, db_, error) &&
                     bindText(stmt, 6, record.statsJson, db_, error);
  const bool ok = bound && stepInsert(stmt, db_, error);
  sqlite3_finalize(stmt);
  if (!ok && error.empty())
    error = "insert snapshot failed";
  return ok;
}

bool Store::insertDefect(const DefectRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT INTO defect(id,snapshot_id,fingerprint,checker_id,integrity,impact,state,"
      "first_snapshot_id,last_snapshot_id,occurrence_count) "
      "VALUES(?,?,?,?,?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "prepare failed: ", error);
    return false;
  }
  const bool bound = bindText(stmt, 1, record.id, db_, error) &&
                     bindText(stmt, 2, record.snapshotId, db_, error) &&
                     bindText(stmt, 3, record.fingerprint, db_, error) &&
                     bindText(stmt, 4, record.checkerId, db_, error) &&
                     (sqlite3_bind_int(stmt, 5, record.integrity) == SQLITE_OK) &&
                     bindText(stmt, 6, record.impact, db_, error) &&
                     bindText(stmt, 7, record.state, db_, error) &&
                     bindText(stmt, 8, record.firstSnapshotId, db_, error) &&
                     bindText(stmt, 9, record.lastSnapshotId, db_, error) &&
                     (sqlite3_bind_int(stmt, 10, record.occurrenceCount) == SQLITE_OK);
  if (!bound && error.empty())
    setDbError(db_, "bind failed: ", error);
  const bool ok = bound && stepInsert(stmt, db_, error);
  sqlite3_finalize(stmt);
  if (!ok && error.empty())
    error = "insert defect failed";
  return ok;
}

bool Store::insertDefect(const analysis::Defect& defect, const std::string& snapshotId) {
  DefectRecord record;
  record.id = defect.id;
  record.snapshotId = snapshotId;
  record.fingerprint = defect.fingerprint;
  record.checkerId = defect.checker.id;
  record.integrity = defect.integrity;
  record.impact = analysis::impactToString(defect.impact);
  record.state = analysis::stateToString(defect.state);
  record.firstSnapshotId = defect.firstSnapshot;
  record.lastSnapshotId = defect.lastSnapshot;
  record.occurrenceCount = defect.occurrenceCount;
  return insertDefect(record);
}

std::vector<SnapshotRecord> Store::listSnapshots() {
  std::vector<SnapshotRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT id,project,created_at,capture_hash,toolchain,stats_json "
                    "FROM snapshot ORDER BY id";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "list prepare failed: ", error);
    return rows;
  }
  int rc = SQLITE_OK;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    SnapshotRecord record;
    record.id = columnText(stmt, 0);
    record.project = columnText(stmt, 1);
    record.createdAt = columnText(stmt, 2);
    record.captureHash = columnText(stmt, 3);
    record.toolchain = columnText(stmt, 4);
    record.statsJson = columnText(stmt, 5);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list step failed: ", error);
  sqlite3_finalize(stmt);
  return rows;
}

std::vector<DefectRecord> Store::listDefects(const std::string& snapshotId) {
  std::vector<DefectRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  sqlite3_stmt* stmt = nullptr;
  const bool filtered = !snapshotId.empty();
  const char* sql = filtered
                        ? "SELECT id,snapshot_id,fingerprint,checker_id,integrity,impact,state,"
                          "first_snapshot_id,last_snapshot_id,occurrence_count "
                          "FROM defect WHERE snapshot_id=? ORDER BY id"
                        : "SELECT id,snapshot_id,fingerprint,checker_id,integrity,impact,state,"
                          "first_snapshot_id,last_snapshot_id,occurrence_count "
                          "FROM defect ORDER BY id";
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
    DefectRecord record;
    record.id = columnText(stmt, 0);
    record.snapshotId = columnText(stmt, 1);
    record.fingerprint = columnText(stmt, 2);
    record.checkerId = columnText(stmt, 3);
    record.integrity = sqlite3_column_int(stmt, 4);
    record.impact = columnText(stmt, 5);
    record.state = columnText(stmt, 6);
    record.firstSnapshotId = columnText(stmt, 7);
    record.lastSnapshotId = columnText(stmt, 8);
    record.occurrenceCount = sqlite3_column_int(stmt, 9);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list step failed: ", error);
  sqlite3_finalize(stmt);
  return rows;
}

bool Store::insertTriageLog(const TriageRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql =
      "INSERT OR REPLACE INTO triage_log(id,defect_id,from_state,to_state,actor,comment,at) "
      "VALUES(?,?,?,?,?,?,?)";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "prepare failed: ", error);
    return false;
  }
  const bool bound =
      bindText(stmt, 1, record.id, db_, error) && bindText(stmt, 2, record.defectId, db_, error) &&
      bindText(stmt, 3, record.fromState, db_, error) &&
      bindText(stmt, 4, record.toState, db_, error) &&
      bindText(stmt, 5, record.actor, db_, error) &&
      bindText(stmt, 6, record.comment, db_, error) && bindText(stmt, 7, record.at, db_, error);
  const bool ok = bound && stepInsert(stmt, db_, error);
  sqlite3_finalize(stmt);
  if (!ok && error.empty())
    error = "insert triage log failed";
  return ok;
}

std::vector<TriageRecord> Store::listTriageLogs() {
  std::vector<TriageRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT id,defect_id,from_state,to_state,actor,comment,at "
                    "FROM triage_log ORDER BY id";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "list prepare failed: ", error);
    return rows;
  }
  int rc = SQLITE_OK;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    TriageRecord record;
    record.id = columnText(stmt, 0);
    record.defectId = columnText(stmt, 1);
    record.fromState = columnText(stmt, 2);
    record.toState = columnText(stmt, 3);
    record.actor = columnText(stmt, 4);
    record.comment = columnText(stmt, 5);
    record.at = columnText(stmt, 6);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list step failed: ", error);
  sqlite3_finalize(stmt);
  return rows;
}

std::vector<std::string> Store::listTables() {
  std::vector<std::string> tables;
  if (!db_) {
    error = "store is not open";
    return tables;
  }
  sqlite3_stmt* stmt = nullptr;
  const char* sql = "SELECT name FROM sqlite_master WHERE type='table' "
                    "AND name NOT LIKE 'sqlite_%' ORDER BY name";
  if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
    setDbError(db_, "table list prepare failed: ", error);
    return tables;
  }
  int rc = SQLITE_OK;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW)
    tables.push_back(columnText(stmt, 0));
  if (rc != SQLITE_DONE)
    setDbError(db_, "table list step failed: ", error);
  sqlite3_finalize(stmt);
  return tables;
}

} // namespace kagami::backend
