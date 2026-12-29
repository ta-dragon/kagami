// src/kagami/backend/store.cpp — Backend.Store (T-49).

#include "backend/store.h"

#include <sqlite3.h>

#include <algorithm>
#include <utility>

namespace kagami::backend {

namespace {

// Tables as the unversioned (v0/v1) releases created them; migration runs
// this first so that every source table exists.
const char* kSchemaV1 = R"SQL(
CREATE TABLE IF NOT EXISTS snapshot(id TEXT PRIMARY KEY, project TEXT, created_at TEXT,
  capture_hash TEXT, toolchain TEXT, stats_json TEXT);
CREATE TABLE IF NOT EXISTS compilation_unit(id TEXT PRIMARY KEY, snapshot_id TEXT,
  source_path TEXT, language TEXT, std TEXT, command TEXT, content_hash TEXT, diag_json TEXT);
CREATE TABLE IF NOT EXISTS "function"(id TEXT PRIMARY KEY, cu_id TEXT, mangled_name TEXT,
  demangled_name TEXT, loc_start TEXT, loc_end TEXT, summary_blob BLOB);
CREATE TABLE IF NOT EXISTS defect(id TEXT PRIMARY KEY, snapshot_id TEXT, fingerprint TEXT,
  checker_id TEXT, integrity INTEGER, impact TEXT, state TEXT, first_snapshot_id TEXT,
  last_snapshot_id TEXT, occurrence_count INTEGER);
CREATE TABLE IF NOT EXISTS defect_event(id TEXT PRIMARY KEY, defect_id TEXT, seq INTEGER,
  kind TEXT, symbol_ref TEXT, value_repr TEXT, cu_id TEXT, loc TEXT);
CREATE TABLE IF NOT EXISTS defect_location(defect_id TEXT, cu_id TEXT, loc_start TEXT,
  loc_end TEXT, role TEXT);
CREATE TABLE IF NOT EXISTS baseline(id TEXT PRIMARY KEY, project_id TEXT, snapshot_id TEXT,
  created_at TEXT, name TEXT);
CREATE TABLE IF NOT EXISTS metric(id TEXT PRIMARY KEY, snapshot_id TEXT, scope_json TEXT,
  kind TEXT, value REAL);
)SQL";

const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS snapshot(
  id TEXT NOT NULL PRIMARY KEY,
  project TEXT,
  created_at TEXT,
  capture_hash TEXT,
  toolchain TEXT,
  stats_json TEXT,
  fingerprint_scheme INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS compilation_unit(
  id TEXT NOT NULL,
  snapshot_id TEXT NOT NULL REFERENCES snapshot(id) ON DELETE CASCADE,
  source_path TEXT,
  language TEXT,
  std TEXT,
  command TEXT,
  content_hash TEXT,
  diag_json TEXT,
  PRIMARY KEY(snapshot_id, id)
);
CREATE TABLE IF NOT EXISTS "function"(
  snapshot_id TEXT NOT NULL REFERENCES snapshot(id) ON DELETE CASCADE,
  id INTEGER NOT NULL,
  cu_id TEXT,
  mangled_name TEXT,
  demangled_name TEXT,
  loc_start TEXT,
  loc_end TEXT,
  summary_blob BLOB,
  PRIMARY KEY(snapshot_id, id),
  FOREIGN KEY(snapshot_id, cu_id) REFERENCES compilation_unit(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS issue(
  fingerprint TEXT NOT NULL PRIMARY KEY,
  scheme INTEGER NOT NULL,
  checker_id TEXT
);
CREATE TABLE IF NOT EXISTS defect(
  snapshot_id TEXT NOT NULL REFERENCES snapshot(id) ON DELETE CASCADE,
  id TEXT NOT NULL,
  fingerprint TEXT REFERENCES issue(fingerprint),
  checker_id TEXT,
  integrity INTEGER,
  impact TEXT,
  state TEXT,
  first_snapshot_id TEXT,
  last_snapshot_id TEXT,
  occurrence_count INTEGER,
  checker_name TEXT,
  function_name TEXT,
  definition_file TEXT,
  function_signature TEXT,
  sink_anchor TEXT,
  cwe TEXT,
  standards TEXT,
  function_id INTEGER,
  PRIMARY KEY(snapshot_id, id),
  FOREIGN KEY(snapshot_id, function_id) REFERENCES "function"(snapshot_id, id) ON DELETE CASCADE
);
CREATE INDEX IF NOT EXISTS defect_by_fingerprint ON defect(fingerprint);
CREATE TABLE IF NOT EXISTS defect_event(
  snapshot_id TEXT NOT NULL,
  defect_id TEXT NOT NULL,
  ordinal INTEGER NOT NULL,
  seq INTEGER,
  kind TEXT,
  symbol_ref TEXT,
  value_repr TEXT,
  condition_text TEXT,
  taken INTEGER,
  file TEXT,
  line INTEGER,
  col INTEGER,
  PRIMARY KEY(snapshot_id, defect_id, ordinal),
  FOREIGN KEY(snapshot_id, defect_id) REFERENCES defect(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS defect_location(
  snapshot_id TEXT NOT NULL,
  defect_id TEXT NOT NULL,
  role TEXT NOT NULL,
  file TEXT,
  line INTEGER,
  col INTEGER,
  PRIMARY KEY(snapshot_id, defect_id, role),
  FOREIGN KEY(snapshot_id, defect_id) REFERENCES defect(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS defect_note(
  snapshot_id TEXT NOT NULL,
  defect_id TEXT NOT NULL,
  ordinal INTEGER NOT NULL,
  note TEXT,
  PRIMARY KEY(snapshot_id, defect_id, ordinal),
  FOREIGN KEY(snapshot_id, defect_id) REFERENCES defect(snapshot_id, id) ON DELETE CASCADE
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
  snapshot_id TEXT REFERENCES snapshot(id) ON DELETE CASCADE,
  created_at TEXT,
  name TEXT
);
CREATE TABLE IF NOT EXISTS metric(
  id TEXT PRIMARY KEY,
  snapshot_id TEXT REFERENCES snapshot(id) ON DELETE CASCADE,
  scope_json TEXT,
  kind TEXT,
  value REAL
);
CREATE TRIGGER IF NOT EXISTS snapshot_gone AFTER DELETE ON snapshot BEGIN
  UPDATE defect SET first_snapshot_id = snapshot_id WHERE first_snapshot_id = OLD.id;
  UPDATE defect SET last_snapshot_id = snapshot_id WHERE last_snapshot_id = OLD.id;
END;
CREATE TRIGGER IF NOT EXISTS defect_gone AFTER DELETE ON defect BEGIN
  DELETE FROM issue WHERE fingerprint = OLD.fingerprint
    AND NOT EXISTS (SELECT 1 FROM defect WHERE fingerprint = OLD.fingerprint);
END;
)SQL";

// T-83, additive: run on every open, so no schema version change.
const char* kSideSchema = R"SQL(
CREATE TABLE IF NOT EXISTS issue_state(fingerprint TEXT NOT NULL PRIMARY KEY, state TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS unit_info(
  snapshot_id TEXT NOT NULL,
  unit_id TEXT NOT NULL,
  status TEXT NOT NULL,
  includes TEXT,
  PRIMARY KEY(snapshot_id, unit_id),
  FOREIGN KEY(snapshot_id, unit_id) REFERENCES compilation_unit(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS truncated_function(
  snapshot_id TEXT NOT NULL REFERENCES snapshot(id) ON DELETE CASCADE,
  function_id INTEGER NOT NULL,
  PRIMARY KEY(snapshot_id, function_id)
);
CREATE TABLE IF NOT EXISTS unit_diagnostic(
  snapshot_id TEXT NOT NULL,
  unit_id TEXT NOT NULL,
  ordinal INTEGER NOT NULL,
  severity TEXT,
  file TEXT,
  line INTEGER,
  col INTEGER,
  message TEXT,
  PRIMARY KEY(snapshot_id, unit_id, ordinal),
  FOREIGN KEY(snapshot_id, unit_id) REFERENCES compilation_unit(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS defect_unit(
  snapshot_id TEXT NOT NULL,
  defect_id TEXT NOT NULL,
  ordinal INTEGER NOT NULL,
  file TEXT NOT NULL,
  PRIMARY KEY(snapshot_id, defect_id, ordinal),
  FOREIGN KEY(snapshot_id, defect_id) REFERENCES defect(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS unit_capture(
  snapshot_id TEXT NOT NULL,
  unit_id TEXT NOT NULL,
  directory TEXT NOT NULL,
  output TEXT,
  PRIMARY KEY(snapshot_id, unit_id),
  FOREIGN KEY(snapshot_id, unit_id) REFERENCES compilation_unit(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS unit_arg(
  snapshot_id TEXT NOT NULL,
  unit_id TEXT NOT NULL,
  ordinal INTEGER NOT NULL,
  arg TEXT NOT NULL,
  PRIMARY KEY(snapshot_id, unit_id, ordinal),
  FOREIGN KEY(snapshot_id, unit_id) REFERENCES compilation_unit(snapshot_id, id) ON DELETE CASCADE
);
CREATE TABLE IF NOT EXISTS rule_setting(checker_id TEXT NOT NULL PRIMARY KEY,
  enabled INTEGER NOT NULL);
)SQL";

// v0/v1 -> v2. Rows whose snapshot was never recorded keep their data under an
// empty snapshot. Migrated fingerprints are scheme 1. The old event, location
// and function tables had no writer, so there is nothing to carry over.
const char* kMigratePrepare = R"SQL(
ALTER TABLE snapshot RENAME TO snapshot_v1;
ALTER TABLE compilation_unit RENAME TO compilation_unit_v1;
ALTER TABLE defect RENAME TO defect_v1;
ALTER TABLE baseline RENAME TO baseline_v1;
ALTER TABLE metric RENAME TO metric_v1;
DROP TABLE "function";
DROP TABLE defect_event;
DROP TABLE defect_location;
)SQL";

const char* kMigrateCopy = R"SQL(
INSERT INTO snapshot SELECT id,project,created_at,capture_hash,toolchain,stats_json,1
  FROM snapshot_v1;
INSERT OR IGNORE INTO snapshot(id,fingerprint_scheme)
  SELECT IFNULL(snapshot_id,''),1 FROM defect_v1
  UNION SELECT IFNULL(snapshot_id,''),1 FROM compilation_unit_v1
  UNION SELECT snapshot_id,1 FROM baseline_v1 WHERE snapshot_id IS NOT NULL
  UNION SELECT snapshot_id,1 FROM metric_v1 WHERE snapshot_id IS NOT NULL;
INSERT INTO compilation_unit SELECT id,IFNULL(snapshot_id,''),source_path,language,std,command,
  content_hash,diag_json FROM compilation_unit_v1;
INSERT OR IGNORE INTO issue SELECT fingerprint,1,checker_id FROM defect_v1
  WHERE fingerprint <> '' ORDER BY id;
INSERT INTO defect(snapshot_id,id,fingerprint,checker_id,integrity,impact,state,first_snapshot_id,
  last_snapshot_id,occurrence_count)
  SELECT IFNULL(snapshot_id,''),id,NULLIF(fingerprint,''),checker_id,integrity,impact,state,
  first_snapshot_id,last_snapshot_id,occurrence_count FROM defect_v1;
INSERT INTO baseline SELECT * FROM baseline_v1;
INSERT INTO metric SELECT * FROM metric_v1;
DROP TABLE snapshot_v1;
DROP TABLE compilation_unit_v1;
DROP TABLE defect_v1;
DROP TABLE baseline_v1;
DROP TABLE metric_v1;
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

/// Prepared statement with sequential binding; the first failure sticks.
class Stmt {
 public:
  Stmt(sqlite3* db, const char* sql) {
    ok_ = sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) == SQLITE_OK;
  }
  ~Stmt() { sqlite3_finalize(stmt_); }
  Stmt(const Stmt&) = delete;
  Stmt& operator=(const Stmt&) = delete;

  Stmt& text(const std::string& v) {
    ok_ = ok_ && sqlite3_bind_text(stmt_, ++index_, v.c_str(), static_cast<int>(v.size()),
                                   SQLITE_TRANSIENT) == SQLITE_OK;
    return *this;
  }
  Stmt& integer(int v) {
    ok_ = ok_ && sqlite3_bind_int(stmt_, ++index_, v) == SQLITE_OK;
    return *this;
  }
  Stmt& null() {
    ok_ = ok_ && sqlite3_bind_null(stmt_, ++index_) == SQLITE_OK;
    return *this;
  }
  /// Execute a write and reset for the next set of bindings.
  bool run() {
    const bool done = ok_ && sqlite3_step(stmt_) == SQLITE_DONE;
    if (done)
      rewind();
    return done;
  }
  /// SQLITE_ROW / SQLITE_DONE / error code.
  int step() { return ok_ ? sqlite3_step(stmt_) : SQLITE_ERROR; }
  void rewind() {
    sqlite3_reset(stmt_);
    index_ = 0;
  }
  std::string column(int i) const { return columnText(stmt_, i); }
  int columnInt(int i) const { return sqlite3_column_int(stmt_, i); }
  bool isNull(int i) const { return sqlite3_column_type(stmt_, i) == SQLITE_NULL; }

 private:
  sqlite3_stmt* stmt_ = nullptr;
  int index_ = 0;
  bool ok_ = false;
};

// Taxonomy columns: cwe "476,561"; standards "name US item US item RS ...".
std::string joinCwe(const std::vector<int>& cwe) {
  std::string out;
  for (int v : cwe)
    out += std::to_string(v) + ",";
  return out;
}

std::string joinStandards(const analysis::Taxonomy& t) {
  std::string out;
  for (const auto& [name, items] : t.standards) {
    out += name;
    for (const std::string& item : items)
      out += '\x1f' + item;
    out += '\x1e';
  }
  return out;
}

std::vector<std::string> split(const std::string& s, char separator) {
  std::vector<std::string> out;
  size_t start = 0;
  for (size_t at; (at = s.find(separator, start)) != std::string::npos; start = at + 1)
    out.push_back(s.substr(start, at - start));
  if (start < s.size())
    out.push_back(s.substr(start));
  return out;
}

int queryInt(sqlite3* db, const char* sql, int fallback) {
  Stmt stmt(db, sql);
  return stmt.step() == SQLITE_ROW ? stmt.columnInt(0) : fallback;
}

} // namespace

DefectRecord toRecord(const analysis::Defect& defect) {
  DefectRecord record;
  record.id = defect.id;
  record.fingerprint = defect.fingerprint;
  record.checkerId = defect.checker.id;
  record.checkerName = defect.checker.name;
  record.taxonomy = defect.taxonomy;
  record.integrity = defect.integrity;
  record.impact = analysis::impactToString(defect.impact);
  record.state = analysis::stateToString(defect.state);
  record.firstSnapshotId = defect.firstSnapshot;
  record.lastSnapshotId = defect.lastSnapshot;
  record.occurrenceCount = defect.occurrenceCount;
  record.location = defect.location;
  record.function = defect.function;
  record.definitionFile = defect.definitionFile;
  record.functionSignature = defect.functionSignature;
  record.sinkAnchor = defect.sinkAnchor;
  record.events = defect.events;
  record.notes = defect.notes;
  record.occurrenceTus = defect.occurrenceTus;
  return record;
}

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
  sqlite3_busy_timeout(db_, 10000); // concurrent analyses wait, not fail
  if (!prepareSchema()) {
    const std::string saved = error;
    close();
    error = saved;
    return false;
  }
  error.clear();
  return true;
}

bool Store::prepareSchema() {
  // Read the version before any write: a newer DB must stay untouched.
  const int version = queryInt(db_, "PRAGMA user_version", -1);
  if (version < 0) {
    setDbError(db_, "schema failed: ", error);
    return false;
  }
  if (version > kSchemaVersion) {
    error = "database schema version " + std::to_string(version) +
            " is newer than this build supports (" + std::to_string(kSchemaVersion) + ")";
    return false;
  }
  if (version < kSchemaVersion) {
    // Table renames and copies need the checks off; they are verified below.
    if (!execute("PRAGMA foreign_keys=OFF") || !execute("BEGIN IMMEDIATE"))
      return false;
    auto fail = [this]() {
      const std::string saved = error;
      execute("ROLLBACK");
      error = saved;
      return false;
    };
    // Another process may have migrated while we waited for the lock.
    if (queryInt(db_, "PRAGMA user_version", -1) < kSchemaVersion) {
      const bool legacy = queryInt(db_,
                                   "SELECT COUNT(*) FROM sqlite_master "
                                   "WHERE type='table' AND name='snapshot'",
                                   0) > 0;
      if (legacy && (!execute(kSchemaV1) || !execute(kMigratePrepare)))
        return fail();
      if (!execute(kSchema) || (legacy && !execute(kMigrateCopy)))
        return fail();
      if (queryInt(db_, "SELECT COUNT(*) FROM pragma_foreign_key_check", -1) != 0) {
        error = "schema migration left dangling rows";
        return fail();
      }
      if (!execute(("PRAGMA user_version=" + std::to_string(kSchemaVersion)).c_str()))
        return fail();
    }
    if (!execute("COMMIT"))
      return fail();
  }
  return execute(kSideSchema) && execute("PRAGMA foreign_keys=ON");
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
  Stmt stmt(db_, "INSERT INTO snapshot(id,project,created_at,capture_hash,toolchain,stats_json,"
                 "fingerprint_scheme) VALUES(?,?,?,?,?,?,?)");
  stmt.text(record.id).text(record.project).text(record.createdAt).text(record.captureHash);
  stmt.text(record.toolchain).text(record.statsJson).integer(record.fingerprintScheme);
  if (stmt.run())
    return true;
  setDbError(db_, "insert snapshot failed: ", error);
  return false;
}

bool Store::ensureSnapshot(const std::string& id) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  Stmt stmt(db_, "INSERT OR IGNORE INTO snapshot(id,fingerprint_scheme) VALUES(?,?)");
  if (stmt.text(id).integer(kFingerprintScheme).run())
    return true;
  setDbError(db_, "insert snapshot failed: ", error);
  return false;
}

bool Store::insertResult(const ResultRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  Stmt stmt(db_, "INSERT INTO \"function\"(snapshot_id,id,demangled_name,loc_start) "
                 "VALUES(?,?,?,?)");
  if (stmt.text(record.snapshotId)
          .integer(record.ordinal)
          .text(record.function)
          .text(record.file)
          .run()) {
    if (!record.truncated)
      return true;
    Stmt cut(db_, "INSERT INTO truncated_function(snapshot_id,function_id) VALUES(?,?)");
    if (cut.text(record.snapshotId).integer(record.ordinal).run())
      return true;
  }
  setDbError(db_, "insert function failed: ", error);
  return false;
}

bool Store::insertDefect(const DefectRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  if (!execute("SAVEPOINT insert_defect"))
    return false;

  auto write = [&]() {
    if (!record.fingerprint.empty()) {
      Stmt issue(db_, "INSERT OR IGNORE INTO issue(fingerprint,scheme,checker_id) VALUES(?,"
                      "IFNULL((SELECT fingerprint_scheme FROM snapshot WHERE id=?),?),?)");
      issue.text(record.fingerprint).text(record.snapshotId).integer(kFingerprintScheme);
      if (!issue.text(record.checkerId).run())
        return false;
    }
    Stmt row(db_, "INSERT INTO defect(snapshot_id,id,fingerprint,checker_id,integrity,impact,state,"
                  "first_snapshot_id,last_snapshot_id,occurrence_count,checker_name,function_name,"
                  "definition_file,function_signature,sink_anchor,cwe,standards,function_id) "
                  "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    row.text(record.snapshotId).text(record.id);
    record.fingerprint.empty() ? row.null() : row.text(record.fingerprint);
    row.text(record.checkerId).integer(record.integrity).text(record.impact).text(record.state);
    row.text(record.firstSnapshotId).text(record.lastSnapshotId).integer(record.occurrenceCount);
    row.text(record.checkerName).text(record.function).text(record.definitionFile);
    row.text(record.functionSignature).text(record.sinkAnchor);
    row.text(joinCwe(record.taxonomy.cwe)).text(joinStandards(record.taxonomy));
    record.resultOrdinal < 0 ? row.null() : row.integer(record.resultOrdinal);
    if (!row.run())
      return false;

    Stmt location(db_, "INSERT INTO defect_location(snapshot_id,defect_id,role,file,line,col) "
                       "VALUES(?,?,'primary',?,?,?)");
    location.text(record.snapshotId).text(record.id).text(record.location.file);
    if (!location.integer(record.location.line).integer(record.location.column).run())
      return false;

    Stmt event(db_, "INSERT INTO defect_event(snapshot_id,defect_id,ordinal,seq,kind,symbol_ref,"
                    "value_repr,condition_text,taken,file,line,col) "
                    "VALUES(?,?,?,?,?,?,?,?,?,?,?,?)");
    int ordinal = 0;
    for (const analysis::DefectEvent& e : record.events) {
      event.text(record.snapshotId).text(record.id).integer(ordinal++).integer(e.seq);
      event.text(e.kind).text(e.symbol).text(e.value).text(e.condition);
      e.hasTaken ? event.integer(e.taken ? 1 : 0) : event.null();
      if (!event.text(e.loc.file).integer(e.loc.line).integer(e.loc.column).run())
        return false;
    }

    Stmt note(db_, "INSERT INTO defect_note(snapshot_id,defect_id,ordinal,note) VALUES(?,?,?,?)");
    ordinal = 0;
    for (const std::string& text : record.notes) {
      if (!note.text(record.snapshotId).text(record.id).integer(ordinal++).text(text).run())
        return false;
    }

    Stmt unit(db_, "INSERT INTO defect_unit(snapshot_id,defect_id,ordinal,file) VALUES(?,?,?,?)");
    ordinal = 0;
    for (const std::string& file : record.occurrenceTus) {
      if (!unit.text(record.snapshotId).text(record.id).integer(ordinal++).text(file).run())
        return false;
    }
    return true;
  };

  if (write())
    return execute("RELEASE insert_defect");
  std::string failure;
  setDbError(db_, "insert defect failed: ", failure);
  execute("ROLLBACK TO insert_defect");
  execute("RELEASE insert_defect");
  error = failure;
  return false;
}

bool Store::insertDefect(const analysis::Defect& defect, const std::string& snapshotId) {
  DefectRecord record = toRecord(defect);
  record.snapshotId = snapshotId;
  return insertDefect(record);
}

std::vector<SnapshotRecord> Store::listSnapshots() {
  std::vector<SnapshotRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  Stmt stmt(db_, "SELECT id,project,created_at,capture_hash,toolchain,stats_json,"
                 "fingerprint_scheme FROM snapshot ORDER BY id");
  int rc = SQLITE_OK;
  while ((rc = stmt.step()) == SQLITE_ROW) {
    SnapshotRecord record;
    record.id = stmt.column(0);
    record.project = stmt.column(1);
    record.createdAt = stmt.column(2);
    record.captureHash = stmt.column(3);
    record.toolchain = stmt.column(4);
    record.statsJson = stmt.column(5);
    record.fingerprintScheme = stmt.columnInt(6);
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list snapshots failed: ", error);
  return rows;
}

std::vector<ResultRecord> Store::listResults(const std::string& snapshotId) {
  std::vector<ResultRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  Stmt stmt(db_, "SELECT f.snapshot_id,f.id,demangled_name,loc_start,t.function_id IS NOT NULL "
                 "FROM \"function\" f LEFT JOIN truncated_function t "
                 "ON t.snapshot_id=f.snapshot_id AND t.function_id=f.id "
                 "WHERE ?1='' OR f.snapshot_id=?1 ORDER BY f.snapshot_id,f.id");
  stmt.text(snapshotId);
  int rc = SQLITE_OK;
  while ((rc = stmt.step()) == SQLITE_ROW)
    rows.push_back({stmt.column(0), stmt.columnInt(1), stmt.column(2), stmt.column(3),
                    stmt.columnInt(4) != 0});
  if (rc != SQLITE_DONE)
    setDbError(db_, "list functions failed: ", error);
  return rows;
}

std::vector<DefectRecord> Store::listDefects(const std::string& snapshotId) {
  std::vector<DefectRecord> rows;
  if (!db_) {
    error = "store is not open";
    return rows;
  }
  Stmt stmt(db_, "SELECT d.id,d.snapshot_id,d.fingerprint,d.checker_id,d.integrity,d.impact,"
                 "d.state,d.first_snapshot_id,d.last_snapshot_id,d.occurrence_count,"
                 "d.checker_name,d.function_name,d.definition_file,d.function_signature,"
                 "d.sink_anchor,d.cwe,d.standards,d.function_id,l.file,l.line,l.col "
                 "FROM defect d LEFT JOIN defect_location l ON l.snapshot_id=d.snapshot_id "
                 "AND l.defect_id=d.id AND l.role='primary' "
                 "WHERE ?1='' OR d.snapshot_id=?1 ORDER BY d.id,d.snapshot_id");
  Stmt events(db_, "SELECT seq,kind,symbol_ref,value_repr,condition_text,taken,file,line,col "
                   "FROM defect_event WHERE snapshot_id=? AND defect_id=? ORDER BY ordinal");
  Stmt units(db_, "SELECT file FROM defect_unit WHERE snapshot_id=? AND defect_id=? "
                  "ORDER BY ordinal");
  Stmt notes(db_, "SELECT note FROM defect_note WHERE snapshot_id=? AND defect_id=? "
                  "ORDER BY ordinal");
  stmt.text(snapshotId);
  int rc = SQLITE_OK;
  while ((rc = stmt.step()) == SQLITE_ROW) {
    DefectRecord record;
    record.id = stmt.column(0);
    record.snapshotId = stmt.column(1);
    record.fingerprint = stmt.column(2);
    record.checkerId = stmt.column(3);
    record.integrity = stmt.columnInt(4);
    record.impact = stmt.column(5);
    record.state = stmt.column(6);
    record.firstSnapshotId = stmt.column(7);
    record.lastSnapshotId = stmt.column(8);
    record.occurrenceCount = stmt.columnInt(9);
    record.checkerName = stmt.column(10);
    record.function = stmt.column(11);
    record.definitionFile = stmt.column(12);
    record.functionSignature = stmt.column(13);
    record.sinkAnchor = stmt.column(14);
    for (const std::string& v : split(stmt.column(15), ','))
      record.taxonomy.cwe.push_back(std::stoi(v));
    for (const std::string& standard : split(stmt.column(16), '\x1e')) {
      std::vector<std::string> parts = split(standard, '\x1f');
      if (parts.empty())
        continue;
      const std::string name = parts.front();
      parts.erase(parts.begin());
      record.taxonomy.standards.push_back({name, std::move(parts)});
    }
    record.resultOrdinal = stmt.isNull(17) ? -1 : stmt.columnInt(17);
    record.location = {stmt.column(18), stmt.columnInt(19), stmt.columnInt(20)};

    events.rewind();
    events.text(record.snapshotId).text(record.id);
    int sub = SQLITE_OK;
    while ((sub = events.step()) == SQLITE_ROW) {
      analysis::DefectEvent e;
      e.seq = events.columnInt(0);
      e.kind = events.column(1);
      e.symbol = events.column(2);
      e.value = events.column(3);
      e.condition = events.column(4);
      e.hasTaken = !events.isNull(5);
      e.taken = events.columnInt(5) != 0;
      e.loc = {events.column(6), events.columnInt(7), events.columnInt(8)};
      record.events.push_back(std::move(e));
    }
    if (sub != SQLITE_DONE)
      break;
    notes.rewind();
    notes.text(record.snapshotId).text(record.id);
    while ((sub = notes.step()) == SQLITE_ROW)
      record.notes.push_back(notes.column(0));
    if (sub != SQLITE_DONE)
      break;
    units.rewind();
    units.text(record.snapshotId).text(record.id);
    while ((sub = units.step()) == SQLITE_ROW)
      record.occurrenceTus.push_back(units.column(0));
    if (sub != SQLITE_DONE)
      break;
    rows.push_back(std::move(record));
  }
  if (rc != SQLITE_DONE)
    setDbError(db_, "list defects failed: ", error);
  return rows;
}

bool Store::insertUnitDetail(const CompilationUnitRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  std::string includes;
  for (const std::string& file : record.includes)
    includes += file + "\n";
  Stmt info(db_, "INSERT INTO unit_info(snapshot_id,unit_id,status,includes) VALUES(?,?,?,?)");
  info.text(record.snapshotId).text(record.id).text(core::tuStatusName(record.status));
  bool ok = info.text(includes).run();
  Stmt diagnostic(db_, "INSERT INTO unit_diagnostic(snapshot_id,unit_id,ordinal,severity,file,"
                       "line,col,message) VALUES(?,?,?,?,?,?,?,?)");
  int ordinal = 0;
  for (const core::TuDiagnostic& d : record.diagnostics) {
    diagnostic.text(record.snapshotId).text(record.id).integer(ordinal++).text(d.severity);
    ok = ok && diagnostic.text(d.file).integer(d.line).integer(d.column).text(d.message).run();
  }
  if (!record.arguments.empty()) {
    Stmt capture(db_,
                 "INSERT INTO unit_capture(snapshot_id,unit_id,directory,output) VALUES(?,?,?,?)");
    capture.text(record.snapshotId).text(record.id).text(record.directory);
    ok = ok && capture.text(record.output).run();
    Stmt argument(db_, "INSERT INTO unit_arg(snapshot_id,unit_id,ordinal,arg) VALUES(?,?,?,?)");
    ordinal = 0;
    for (const std::string& arg : record.arguments) {
      argument.text(record.snapshotId).text(record.id).integer(ordinal++);
      ok = ok && argument.text(arg).run();
    }
  }
  if (!ok)
    setDbError(db_, "insert unit failed: ", error);
  return ok;
}

std::vector<CompilationUnitRecord> Store::listUnitDetails(const std::string& snapshotId) {
  std::vector<CompilationUnitRecord> rows = listCompilationUnits(snapshotId);
  if (!db_)
    return rows;
  Stmt info(db_, "SELECT status,includes FROM unit_info WHERE snapshot_id=? AND unit_id=?");
  Stmt diagnostics(db_, "SELECT severity,file,line,col,message FROM unit_diagnostic "
                        "WHERE snapshot_id=? AND unit_id=? ORDER BY ordinal");
  Stmt capture(db_, "SELECT directory,output FROM unit_capture WHERE snapshot_id=? AND unit_id=?");
  Stmt arguments(db_, "SELECT arg FROM unit_arg WHERE snapshot_id=? AND unit_id=? "
                      "ORDER BY ordinal");
  for (CompilationUnitRecord& row : rows) {
    capture.rewind();
    if (capture.text(row.snapshotId).text(row.id).step() == SQLITE_ROW) {
      row.directory = capture.column(0);
      row.output = capture.column(1);
      arguments.rewind();
      arguments.text(row.snapshotId).text(row.id);
      while (arguments.step() == SQLITE_ROW)
        row.arguments.push_back(arguments.column(0));
    }
    info.rewind();
    info.text(row.snapshotId).text(row.id);
    int rc = info.step();
    if (rc == SQLITE_ROW) {
      const std::string status = info.column(0);
      row.status = status == "complete"  ? core::TuStatus::Complete
                   : status == "partial" ? core::TuStatus::Partial
                                         : core::TuStatus::Failed;
      row.includes = split(info.column(1), '\n');
    }
    diagnostics.rewind();
    diagnostics.text(row.snapshotId).text(row.id);
    while (rc != SQLITE_ERROR && (rc = diagnostics.step()) == SQLITE_ROW)
      row.diagnostics.push_back({diagnostics.column(0), diagnostics.column(1),
                                 diagnostics.columnInt(2), diagnostics.columnInt(3),
                                 diagnostics.column(4)});
    if (rc != SQLITE_DONE) {
      setDbError(db_, "list units failed: ", error);
      break;
    }
  }
  return rows;
}

std::vector<std::string> Store::snapshotHistory() {
  std::vector<std::string> ids;
  if (!db_) {
    error = "store is not open";
    return ids;
  }
  Stmt stmt(db_, "SELECT id FROM snapshot ORDER BY rowid");
  int rc = SQLITE_OK;
  while ((rc = stmt.step()) == SQLITE_ROW)
    ids.push_back(stmt.column(0));
  if (rc != SQLITE_DONE)
    setDbError(db_, "list snapshots failed: ", error);
  return ids;
}

std::string Store::latestSnapshotId() {
  if (!db_) {
    error = "store is not open";
    return "";
  }
  Stmt stmt(db_, "SELECT s.id FROM snapshot s WHERE IFNULL(s.stats_json,'')<>'' "
                 "OR NOT EXISTS (SELECT 1 FROM compilation_unit c WHERE c.snapshot_id=s.id) "
                 "OR EXISTS (SELECT 1 FROM \"function\" f WHERE f.snapshot_id=s.id) "
                 "OR EXISTS (SELECT 1 FROM defect d WHERE d.snapshot_id=s.id) "
                 "ORDER BY s.rowid DESC LIMIT 1");
  const int rc = stmt.step();
  if (rc == SQLITE_ROW)
    return stmt.column(0);
  if (rc != SQLITE_DONE)
    setDbError(db_, "latest snapshot failed: ", error);
  return "";
}

namespace {
const char* kCapturedOnly =
    "IFNULL(s.stats_json,'')='' AND EXISTS (SELECT 1 FROM unit_capture u WHERE u.snapshot_id=s.id)";
} // namespace

bool Store::isCapturedOnly(const std::string& id) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  const std::string sql = std::string("SELECT 1 FROM snapshot s WHERE s.id=? AND ") + kCapturedOnly;
  Stmt stmt(db_, sql.c_str());
  const int rc = stmt.text(id).step();
  if (rc != SQLITE_ROW && rc != SQLITE_DONE)
    setDbError(db_, "read snapshot failed: ", error);
  return rc == SQLITE_ROW;
}

std::string Store::latestCapturedId() {
  if (!db_) {
    error = "store is not open";
    return "";
  }
  const std::string sql = std::string("SELECT s.id FROM snapshot s WHERE ") + kCapturedOnly +
                          " ORDER BY s.rowid DESC LIMIT 1";
  Stmt stmt(db_, sql.c_str());
  const int rc = stmt.step();
  if (rc == SQLITE_ROW)
    return stmt.column(0);
  if (rc != SQLITE_DONE)
    setDbError(db_, "latest capture failed: ", error);
  return "";
}

std::vector<DefectRecord> Store::latestOccurrences(std::vector<DefectRecord> rows) {
  std::map<std::string, size_t> age;
  for (const std::string& id : snapshotHistory())
    age.emplace(id, age.size());
  std::map<std::pair<std::string, std::string>, size_t> newest;
  for (const DefectRecord& row : rows) {
    size_t& best = newest[{row.id, row.fingerprint}];
    best = std::max(best, age[row.snapshotId]);
  }
  std::vector<DefectRecord> out;
  for (DefectRecord& row : rows) {
    if (age[row.snapshotId] == newest[{row.id, row.fingerprint}])
      out.push_back(std::move(row));
  }
  return out;
}

bool Store::carryIssueHistory(DefectRecord& record) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  if (record.fingerprint.empty())
    return true;
  Stmt prior(db_, "SELECT d.first_snapshot_id,d.state,(SELECT COUNT(DISTINCT snapshot_id) FROM "
                  "defect WHERE fingerprint=?1 AND snapshot_id<>?2) FROM defect d JOIN snapshot s "
                  "ON s.id=d.snapshot_id WHERE d.fingerprint=?1 AND d.snapshot_id<>?2 "
                  "ORDER BY s.rowid DESC LIMIT 1");
  prior.text(record.fingerprint).text(record.snapshotId);
  int rc = prior.step();
  if (rc == SQLITE_ROW) {
    if (!prior.column(0).empty())
      record.firstSnapshotId = prior.column(0);
    record.state = prior.column(1);
    record.occurrenceCount = prior.columnInt(2) + 1;
  }
  Stmt state(db_, "SELECT state FROM issue_state WHERE fingerprint=?");
  if (rc != SQLITE_ERROR)
    rc = state.text(record.fingerprint).step();
  if (rc == SQLITE_ROW)
    record.state = state.column(0);
  if (rc == SQLITE_ROW || rc == SQLITE_DONE)
    return true;
  setDbError(db_, "issue history failed: ", error);
  return false;
}

bool Store::setIssueState(const std::string& fingerprint, const std::string& state) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  Stmt issue(db_, "INSERT OR REPLACE INTO issue_state(fingerprint,state) VALUES(?,?)");
  Stmt rows(db_, "UPDATE defect SET state=? WHERE fingerprint=?");
  if (issue.text(fingerprint).text(state).run() && rows.text(state).text(fingerprint).run())
    return true;
  setDbError(db_, "set issue state failed: ", error);
  return false;
}

bool Store::setRuleEnabled(const std::string& checkerId, bool enabled) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  Stmt stmt(db_, "INSERT OR REPLACE INTO rule_setting(checker_id,enabled) VALUES(?,?)");
  if (stmt.text(checkerId).integer(enabled ? 1 : 0).run())
    return true;
  setDbError(db_, "set rule failed: ", error);
  return false;
}

std::map<std::string, bool> Store::ruleSettings() {
  std::map<std::string, bool> out;
  if (!db_) {
    error = "store is not open";
    return out;
  }
  Stmt stmt(db_, "SELECT checker_id,enabled FROM rule_setting ORDER BY checker_id");
  int rc = SQLITE_OK;
  while ((rc = stmt.step()) == SQLITE_ROW)
    out[stmt.column(0)] = stmt.columnInt(1) != 0;
  if (rc != SQLITE_DONE)
    setDbError(db_, "list rules failed: ", error);
  return out;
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
