// src/kagami/backend/snapshot.cpp — Backend.Snapshot (T-51).

#include "backend/snapshot.h"

#include <sqlite3.h>

#include <algorithm>
#include <map>
#include <utility>

namespace kagami::backend {

bool Store::execute(const char* sql) {
  if (!db_) {
    error = "store is not open";
    return false;
  }
  char* message = nullptr;
  const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &message);
  if (message)
    sqlite3_free(message);
  if (rc != SQLITE_OK) {
    error = std::string("SQL exec failed: ") + sqlite3_errmsg(db_);
    return false;
  }
  error.clear();
  return true;
}

namespace {

/// BEGIN IMMEDIATE, `write`, COMMIT; any failure rolls back and keeps the error.
template <typename Write> bool inTransaction(Store& store, Write write) {
  store.error.clear();
  if (!store.execute("BEGIN IMMEDIATE"))
    return false;
  if (write() && store.execute("COMMIT"))
    return true;
  const std::string saved = store.error;
  store.execute("ROLLBACK");
  store.error = saved;
  return false;
}

bool insertInSnapshot(Store& store, DefectRecord record, const std::string& snapshotId) {
  record.snapshotId = snapshotId;
  if (record.firstSnapshotId.empty())
    record.firstSnapshotId = snapshotId;
  if (record.lastSnapshotId.empty())
    record.lastSnapshotId = snapshotId;
  return store.insertDefect(record);
}

} // namespace

bool createSnapshot(Store& store, const SnapshotRecord& snapshot,
                    const std::vector<DefectRecord>& defects) {
  return inTransaction(store, [&]() {
    if (!store.insertSnapshot(snapshot))
      return false;
    for (const DefectRecord& record : defects) {
      if (!insertInSnapshot(store, record, snapshot.id))
        return false;
    }
    return true;
  });
}

bool saveSnapshot(Store& store, const SnapshotRecord& snapshot,
                  const std::vector<analysis::AnalysisResult>& results,
                  const std::vector<CompilationUnitRecord>& units) {
  return inTransaction(store, [&]() {
    if (!store.insertSnapshot(snapshot))
      return false;
    for (CompilationUnitRecord unit : units) {
      unit.snapshotId = snapshot.id;
      if (!store.insertCompilationUnit(unit))
        return false;
    }
    for (size_t i = 0; i < results.size(); ++i) {
      const int ordinal = static_cast<int>(i);
      if (!store.insertResult({snapshot.id, ordinal, results[i].function, results[i].file}))
        return false;
      for (const analysis::Defect& defect : results[i].defects) {
        DefectRecord record = toRecord(defect);
        record.resultOrdinal = ordinal;
        if (!insertInSnapshot(store, std::move(record), snapshot.id))
          return false;
      }
    }
    return true;
  });
}

SnapshotDiff compareSnapshots(Store& store, const std::string& baseSnapshot,
                              const std::string& targetSnapshot) {
  SnapshotDiff diff;
  store.error.clear();
  auto snapshots = store.listSnapshots();
  if (!store.error.empty()) {
    diff.error = store.error;
    return diff;
  }
  const auto find = [&](const std::string& id) {
    return std::find_if(snapshots.begin(), snapshots.end(),
                        [&](const auto& row) { return row.id == id; });
  };
  const auto base = find(baseSnapshot);
  const auto target = find(targetSnapshot);
  if (base == snapshots.end() || target == snapshots.end()) {
    diff.error = "snapshot not found";
    return diff;
  }
  if (base->fingerprintScheme != target->fingerprintScheme) {
    diff.error = "cannot compare snapshots with different fingerprint schemes (" +
                 std::to_string(base->fingerprintScheme) + " and " +
                 std::to_string(target->fingerprintScheme) + "); analyze the older one again";
    return diff;
  }

  auto baseRows = store.listDefects(baseSnapshot);
  if (!store.error.empty()) {
    diff.error = store.error;
    return diff;
  }
  auto targetRows = store.listDefects(targetSnapshot);
  if (!store.error.empty()) {
    diff.error = store.error;
    return diff;
  }

  // Multiset difference by fingerprint: n rows in base cancel n in target.
  using Groups = std::map<std::string, std::vector<DefectRecord>>;
  Groups baseGroups, targetGroups;
  for (DefectRecord& record : baseRows) {
    if (!record.fingerprint.empty())
      baseGroups[record.fingerprint].push_back(std::move(record));
  }
  for (DefectRecord& record : targetRows) {
    if (!record.fingerprint.empty())
      targetGroups[record.fingerprint].push_back(std::move(record));
  }
  const auto surplus = [](const Groups& from, const Groups& other, std::vector<DefectRecord>& out) {
    for (const auto& [fingerprint, rows] : from) {
      const auto match = other.find(fingerprint);
      const size_t cancelled = match == other.end() ? 0 : match->second.size();
      for (size_t i = cancelled; i < rows.size(); ++i)
        out.push_back(rows[i]);
    }
  };
  surplus(targetGroups, baseGroups, diff.added);
  surplus(baseGroups, targetGroups, diff.fixed);
  return diff;
}

} // namespace kagami::backend
