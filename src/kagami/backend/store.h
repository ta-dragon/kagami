// src/kagami/backend/store.h — Backend.Store (T-49).
//
// Spec trace: docs/spec/02-architecture.md §6.1;
// docs/impl/0003 T-49 (depends T-01).
//
// Schema v2 (PRAGMA user_version = 2; docs/review/0001 R17):
//   - issue (identity, keyed by fingerprint) is separate from defect, its
//     occurrence in one snapshot, keyed by (snapshot_id, id).
//   - location / events / notes live in defect_location / defect_event /
//     defect_note; "function" holds the analyzed functions of a snapshot, so
//     a report built from the DB equals the one built from the analysis.
//   - Foreign keys are on: a row needs its snapshot, and deleting a snapshot
//     cascades. Every insert is atomic (savepoint).
//   - open() creates v2, migrates an unversioned (v0/v1) DB in one
//     transaction, and refuses a newer version without modifying the file.
//   - T-83 side tables, created on every open without a version bump (an older
//     build can ignore them): issue_state (triage state of an issue),
//     unit_info / unit_diagnostic (TU status, included files, diagnostics),
//     defect_unit (TUs that reported a shared header defect) and rule_setting
//     (`rules set`).
//   - T-82 side tables unit_capture / unit_arg: how a captured unit was
//     compiled, arguments as an array.
//   - Listings are ordered and deterministic. SQLite is the pinned
//     amalgamation fetched by CMake (cmake/Versions.cmake).

#pragma once

#include <map>
#include <string>
#include <vector>

#include "analysis/defect.h"
#include "backend/fingerprint.h"
#include "core/tu_status.h"

struct sqlite3;

namespace kagami::backend {

inline constexpr int kSchemaVersion = 2;

struct SnapshotRecord {
  std::string id;
  std::string project;
  std::string createdAt;
  std::string captureHash;
  std::string toolchain;
  std::string statsJson;
  int fingerprintScheme = kFingerprintScheme; ///< snapshots migrated from v1 hold 1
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
  std::string checkerName;
  analysis::Taxonomy taxonomy;
  analysis::SourceLocation location;
  std::string function;
  std::string definitionFile;
  std::string functionSignature;
  std::string sinkAnchor;
  std::vector<analysis::DefectEvent> events;
  std::vector<std::string> notes;
  std::vector<std::string> occurrenceTus; ///< Defect::occurrenceTus
  int resultOrdinal = -1;                 ///< ResultRecord::ordinal; -1 = none
};

/// One analyzed function of a snapshot (table "function"), defects or not.
struct ResultRecord {
  std::string snapshotId;
  int ordinal = 0;
  std::string function;
  std::string file;
  bool truncated = false; ///< its analysis was cut by a limit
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
  // Stored by saveSnapshot, read back by Store::listUnitDetails only.
  core::TuStatus status = core::TuStatus::Complete;
  std::vector<std::string> includes; ///< files the unit included
  std::vector<core::TuDiagnostic> diagnostics;
  // T-82: set for captured units only (compiler arguments, compiler first).
  std::vector<std::string> arguments;
  std::string directory; ///< compiler working directory
  std::string output;    ///< object file, names the configuration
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

/// The DB form of one analysis defect (snapshot ids copied as they are).
DefectRecord toRecord(const analysis::Defect& defect);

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
  bool ensureSnapshot(const std::string& id); ///< insert an empty one if missing
  bool insertResult(const ResultRecord& record);
  std::vector<ResultRecord> listResults(const std::string& snapshotId = "");
  bool insertDefect(const DefectRecord& record);
  bool insertDefect(const analysis::Defect& defect, const std::string& snapshotId);

  std::vector<SnapshotRecord> listSnapshots();
  std::vector<DefectRecord> listDefects(const std::string& snapshotId = "");
  std::vector<std::string> listTables();

  bool insertCompilationUnit(const CompilationUnitRecord& record);
  std::vector<CompilationUnitRecord> listCompilationUnits(const std::string& snapshotId = "");
  /// Status, included files and diagnostics of a unit already inserted.
  bool insertUnitDetail(const CompilationUnitRecord& record);
  /// listCompilationUnits plus status, includes and diagnostics.
  std::vector<CompilationUnitRecord> listUnitDetails(const std::string& snapshotId = "");

  /// Snapshot ids, oldest first (insertion order).
  std::vector<std::string> snapshotHistory();
  /// The newest analyzed snapshot ("" if none). A snapshot holding only
  /// compilation units (captured, not analyzed) is skipped.
  std::string latestSnapshotId();
  /// T-82: captured (capture/build) and not analyzed yet.
  bool isCapturedOnly(const std::string& id);
  /// The newest such snapshot ("" if none).
  std::string latestCapturedId();
  /// One row per (id, fingerprint): the occurrence in the newest snapshot.
  std::vector<DefectRecord> latestOccurrences(std::vector<DefectRecord> rows);

  /// Fill first snapshot, occurrence count and triage state of a defect about
  /// to be stored from the earlier occurrences of its issue.
  bool carryIssueHistory(DefectRecord& record);
  /// Set the triage state of an issue and of all its stored occurrences.
  bool setIssueState(const std::string& fingerprint, const std::string& state);

  bool setRuleEnabled(const std::string& checkerId, bool enabled);
  std::map<std::string, bool> ruleSettings();

  bool insertSuppression(const SuppressionRecord& record);
  std::vector<SuppressionRecord> listSuppressions();

  bool insertTriageLog(const TriageRecord& record);
  std::vector<TriageRecord> listTriageLogs();

 private:
  bool prepareSchema();
  sqlite3* db_ = nullptr;
};

} // namespace kagami::backend
