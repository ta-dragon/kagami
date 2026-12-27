// src/kagami/backend/determinism.cpp — Backend.Determinism (T-54).

#include "backend/determinism.h"

#include "backend/fingerprint.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace kagami::backend {

namespace {

/// Length-prefixed field: <decimal-size>:<bytes>;. Prevents delimiter
/// collisions between snapshot/defect fields.
void appendField(std::string& out, const std::string& field) {
  out += std::to_string(field.size());
  out += ':';
  out += field;
  out += ';';
}

std::string canonicalSnapshot(const SnapshotRecord& snapshot) {
  std::string out;
  appendField(out, "kagami-snapshot-v0");
  appendField(out, "project");
  appendField(out, snapshot.project);
  appendField(out, "captureHash");
  appendField(out, snapshot.captureHash);
  appendField(out, "toolchain");
  appendField(out, snapshot.toolchain);
  appendField(out, "statsJson");
  appendField(out, snapshot.statsJson);
  // snapshot.id and snapshot.createdAt are run-local and deliberately absent.
  return out;
}

std::string canonicalDefect(const DefectRecord& record) {
  if (record.fingerprint.empty())
    return ""; // v0: empty fingerprints do not participate in comparison/hash
  std::string out;
  appendField(out, "defect");
  appendField(out, "fingerprint");
  appendField(out, record.fingerprint);
  appendField(out, "checker");
  appendField(out, record.checkerId);
  appendField(out, "integrity");
  appendField(out, std::to_string(record.integrity));
  appendField(out, "impact");
  appendField(out, record.impact);
  appendField(out, "state");
  appendField(out, record.state);
  appendField(out, "occurrenceCount");
  appendField(out, std::to_string(record.occurrenceCount));
  // record.id/snapshotId/firstSnapshotId/lastSnapshotId are run-local DB
  // identity, not semantic analysis content, and are deliberately absent.
  return out;
}

} // namespace

std::string canonicalSnapshotHash(const SnapshotRecord& snapshot,
                                  const std::vector<DefectRecord>& defects) {
  std::string out = canonicalSnapshot(snapshot);
  std::vector<std::string> canonicalRecords;
  for (const DefectRecord& record : defects) {
    std::string canonical = canonicalDefect(record);
    if (!canonical.empty())
      canonicalRecords.push_back(std::move(canonical));
  }
  // Sort the complete canonical representation, not row ids. Do not dedup:
  // duplicate fingerprints/occurrences remain part of the snapshot identity.
  std::sort(canonicalRecords.begin(), canonicalRecords.end());
  appendField(out, "defectCount");
  appendField(out, std::to_string(static_cast<unsigned long long>(canonicalRecords.size())));
  for (const std::string& record : canonicalRecords) {
    appendField(out, "defect");
    appendField(out, record);
  }
  return sha1Hex(out);
}

SnapshotHashResult snapshotHash(Store& store, const std::string& snapshotId) {
  SnapshotHashResult result;
  store.error.clear();
  auto snapshots = store.listSnapshots();
  if (!store.error.empty()) {
    result.error = store.error;
    return result;
  }

  const SnapshotRecord* snapshot = nullptr;
  for (const SnapshotRecord& row : snapshots) {
    if (row.id == snapshotId) {
      snapshot = &row;
      break;
    }
  }
  if (!snapshot) {
    result.error = "snapshot not found";
    store.error = result.error;
    return result;
  }

  store.error.clear();
  auto defects = store.listDefects(snapshotId);
  if (!store.error.empty()) {
    result.error = store.error;
    return result;
  }
  result.hash = canonicalSnapshotHash(*snapshot, defects);
  store.error.clear();
  return result;
}

} // namespace kagami::backend
