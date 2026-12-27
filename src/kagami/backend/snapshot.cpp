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

bool createSnapshot(Store& store, const SnapshotRecord& snapshot,
                    const std::vector<DefectRecord>& defects) {
  store.error.clear();
  if (!store.execute("BEGIN IMMEDIATE"))
    return false;
  auto rollback = [&store]() {
    const std::string saved = store.error;
    store.execute("ROLLBACK");
    store.error = saved;
  };
  if (!store.insertSnapshot(snapshot)) {
    rollback();
    return false;
  }
  for (DefectRecord record : defects) {
    record.snapshotId = snapshot.id;
    if (record.firstSnapshotId.empty())
      record.firstSnapshotId = snapshot.id;
    if (record.lastSnapshotId.empty())
      record.lastSnapshotId = snapshot.id;
    if (!store.insertDefect(record)) {
      rollback();
      return false;
    }
  }
  if (!store.execute("COMMIT"))
    return false;
  store.error.clear();
  return true;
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
  const bool baseFound = std::any_of(snapshots.begin(), snapshots.end(),
                                     [&](const auto& row) { return row.id == baseSnapshot; });
  const bool targetFound = std::any_of(snapshots.begin(), snapshots.end(),
                                       [&](const auto& row) { return row.id == targetSnapshot; });
  if (!baseFound || !targetFound) {
    diff.error = "snapshot not found";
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

  std::map<std::string, DefectRecord> baseByFingerprint, targetByFingerprint;
  for (const DefectRecord& record : baseRows) {
    if (!record.fingerprint.empty())
      baseByFingerprint.emplace(record.fingerprint, record);
  }
  for (const DefectRecord& record : targetRows) {
    if (!record.fingerprint.empty())
      targetByFingerprint.emplace(record.fingerprint, record);
  }
  for (const auto& [fingerprint, record] : targetByFingerprint) {
    if (baseByFingerprint.find(fingerprint) == baseByFingerprint.end())
      diff.added.push_back(record);
  }
  for (const auto& [fingerprint, record] : baseByFingerprint) {
    if (targetByFingerprint.find(fingerprint) == targetByFingerprint.end())
      diff.fixed.push_back(record);
  }
  return diff;
}

} // namespace kagami::backend
