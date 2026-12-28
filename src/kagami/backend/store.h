// src/kagami/backend/store.h — Backend.Store (T-49).
//
// Spec trace: docs/spec/02-architecture.md §6.1;
// docs/impl/0003 T-49 (depends T-01).
//
// v0 approach: real SQLite store with the spec table names:
//   - Store::open creates the snapshot/compilation_unit/function/defect/
//     defect_event/defect_location/rule/suppression/triage_log/baseline/
//     metric schema (IF NOT EXISTS).
//   - insertSnapshot/insertDefect use prepared statements and bind text /
//     integer fields; duplicate primary keys report Store.error.
//   - listSnapshots/listDefects use ORDER BY id so listing is deterministic;
//     listDefects("") lists all snapshots, a non-empty id filters by
//     snapshot_id. listTables exposes sqlite_master names for schema tests.
//   - The analysis::Defect overload stores the T-01 subset (id, fingerprint,
//     checker id, integrity, impact, state, snapshot ids, occurrence count).
//   - v0 limitations: no event/location/rule row APIs yet; those tables are
//     schema-only until their tasks. SQLite is the pinned
//     amalgamation fetched by CMake (cmake/Versions.cmake).

#pragma once

#include <string>
#include <vector>

#include "analysis/defect.h"

struct sqlite3;

namespace kagami::backend {

struct SnapshotRecord {
  std::string id;
  std::string project;
  std::string createdAt;
  std::string captureHash;
  std::string toolchain;
  std::string statsJson;
};

struct DefectRecord {
  std::string id;
  std::string snapshotId;
  std::string fingerprint;
  std::string checkerId;
  int integrity = 1;
  std::string impact;
  std::string state;
  std::string firstSnapshotId;
  std::string lastSnapshotId;
  int occurrenceCount = 1;
};

struct CompilationUnitRecord {
  std::string id;
  std::string snapshotId;
  std::string sourcePath;
  std::string language;
  std::string standard; ///< spec column "std"
  std::string command;
  std::string contentHash;
  std::string diagJson;
};

struct SuppressionRecord {
  std::string id;
  std::string projectId;
  std::string scopeJson;
  std::string checkerFilter;
  std::string reason;
  std::string createdBy;
  std::string expiresAt;
};

struct TriageRecord {
  std::string id;
  std::string defectId;
  std::string fromState;
  std::string toState;
  std::string actor;
  std::string comment;
  std::string at; ///< deterministic v0: empty; timestamps land later
};

class Store {
 public:
  Store();
  ~Store();
  Store(const Store&) = delete;
  Store& operator=(const Store&) = delete;

  std::string error; ///< last SQLite/open/prepare/step error

  bool open(const std::string& path = ":memory:");
  void close();
  bool execute(const char* sql); ///< T-51 transaction helper

  bool insertSnapshot(const SnapshotRecord& record);
  bool insertDefect(const DefectRecord& record);
  bool insertDefect(const analysis::Defect& defect, const std::string& snapshotId);

  std::vector<SnapshotRecord> listSnapshots();
  std::vector<DefectRecord> listDefects(const std::string& snapshotId = "");
  std::vector<std::string> listTables();

  bool insertCompilationUnit(const CompilationUnitRecord& record);
  std::vector<CompilationUnitRecord> listCompilationUnits(const std::string& snapshotId = "");

  bool insertSuppression(const SuppressionRecord& record);
  std::vector<SuppressionRecord> listSuppressions();

  bool insertTriageLog(const TriageRecord& record);
  std::vector<TriageRecord> listTriageLogs();

 private:
  sqlite3* db_ = nullptr;
};

} // namespace kagami::backend
