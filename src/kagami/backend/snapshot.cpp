// src/kagami/backend/snapshot.cpp — Backend.Snapshot (T-51).

#include "backend/snapshot.h"

#include "core/path.h"

#include <sqlite3.h>

#include <algorithm>
#include <map>
#include <set>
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

/// Was `file` fully analyzed by the target? Its units are those of either
/// snapshot that are the file or include it; a unit the target no longer has
/// counts as removed, not as failed.
bool analyzedCompletely(const std::string& file, const std::vector<CompilationUnitRecord>& base,
                        const std::vector<CompilationUnitRecord>& target) {
  std::set<std::string> units;
  for (const auto* list : {&base, &target}) {
    for (const CompilationUnitRecord& unit : *list) {
      const auto isFile = [&](const std::string& other) { return core::samePath(file, other); };
      if (isFile(unit.sourcePath) ||
          std::any_of(unit.includes.begin(), unit.includes.end(), isFile))
        units.insert(unit.sourcePath);
    }
  }
  // T-89: what those units depend on was needed to find it.
  for (bool grew = true; grew;) {
    grew = false;
    for (const auto* list : {&base, &target}) {
      for (const CompilationUnitRecord& unit : *list) {
        if (!units.count(unit.sourcePath))
          continue;
        for (const CompilationUnitRecord& other : target) {
          if (std::any_of(unit.includes.begin(), unit.includes.end(), [&](const std::string& file) {
                return core::samePath(file, other.sourcePath);
              }))
            grew = units.insert(other.sourcePath).second || grew;
        }
      }
    }
  }
  for (const CompilationUnitRecord& unit : target) {
    // A file no unit is known to reach (e.g. #line) needs every unit.
    if (unit.status != core::TuStatus::Complete && (units.empty() || units.count(unit.sourcePath)))
      return false;
  }
  return true;
}

std::string sqlText(const std::string& value) {
  std::string out = "'";
  for (const char c : value)
    out += c == '\'' ? std::string("''") : std::string(1, c);
  return out + "'";
}

bool insertContent(Store& store, const SnapshotRecord& snapshot,
                   const std::vector<analysis::AnalysisResult>& results,
                   const std::vector<CompilationUnitRecord>& units) {
  for (CompilationUnitRecord unit : units) {
    unit.snapshotId = snapshot.id;
    if (!store.insertCompilationUnit(unit) || !store.insertUnitDetail(unit))
      return false;
  }
  for (size_t i = 0; i < results.size(); ++i) {
    const int ordinal = static_cast<int>(i);
    if (!store.insertResult(
            {snapshot.id, ordinal, results[i].function, results[i].file, results[i].truncated}))
      return false;
    for (const analysis::Defect& defect : results[i].defects) {
      DefectRecord record = toRecord(defect);
      record.resultOrdinal = ordinal;
      record.snapshotId = snapshot.id;
      if (!store.carryIssueHistory(record))
        return false;
      if (!insertInSnapshot(store, std::move(record), snapshot.id))
        return false;
    }
  }
  return true;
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
    return store.insertSnapshot(snapshot) && insertContent(store, snapshot, results, units);
  });
}

bool fillSnapshot(Store& store, const SnapshotRecord& snapshot,
                  const std::vector<analysis::AnalysisResult>& results,
                  const std::vector<CompilationUnitRecord>& units) {
  return inTransaction(store, [&]() {
    // Checked under the write lock: another run may have filled it.
    if (!store.isCapturedOnly(snapshot.id)) {
      if (store.error.empty())
        store.error = "snapshot is already analyzed: " + snapshot.id;
      return false;
    }
    const std::string id = sqlText(snapshot.id);
    const std::string sql =
        "DELETE FROM compilation_unit WHERE snapshot_id=" + id + ";" +
        "UPDATE snapshot SET rowid=(SELECT MAX(rowid)+1 FROM snapshot),project=" +
        sqlText(snapshot.project) + ",capture_hash=" + sqlText(snapshot.captureHash) +
        ",toolchain=" + sqlText(snapshot.toolchain) + ",stats_json=" + sqlText(snapshot.statsJson) +
        " WHERE id=" + id;
    return store.execute(sql.c_str()) && insertContent(store, snapshot, results, units);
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
    diff.error = "snapshot not found: " + (base == snapshots.end() ? baseSnapshot : targetSnapshot);
    return diff;
  }
  if (base->fingerprintScheme != target->fingerprintScheme) {
    diff.error = "cannot compare snapshots with different fingerprint schemes (" +
                 std::to_string(base->fingerprintScheme) + " and " +
                 std::to_string(target->fingerprintScheme) + "); analyze the older one again";
    return diff;
  }

  for (const std::string& id : {baseSnapshot, targetSnapshot}) {
    if (store.isCapturedOnly(id)) {
      diff.error = "snapshot is captured but not analyzed: " + id;
      return diff;
    }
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
  std::vector<DefectRecord> gone;
  surplus(baseGroups, targetGroups, gone);
  for (const auto& [fingerprint, rows] : targetGroups) {
    const auto match = baseGroups.find(fingerprint);
    const size_t common =
        match == baseGroups.end() ? 0 : std::min(rows.size(), match->second.size());
    diff.unchanged.insert(diff.unchanged.end(), rows.begin(), rows.begin() + common);
  }

  const auto baseUnits = store.listUnitDetails(baseSnapshot);
  const auto targetUnits = store.listUnitDetails(targetSnapshot);
  if (!store.error.empty()) {
    diff.error = store.error;
    return diff;
  }
  for (DefectRecord& record : gone) {
    auto& list = analyzedCompletely(record.location.file, baseUnits, targetUnits) ? diff.fixed
                                                                                  : diff.unknown;
    list.push_back(std::move(record));
  }
  return diff;
}

} // namespace kagami::backend
