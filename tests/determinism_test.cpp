// tests/determinism_test.cpp — Backend.Determinism (T-54).

#include "backend/determinism.h"
#include "backend/snapshot.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace kagami::backend;

namespace {

SnapshotRecord makeSnapshot(const std::string& id, const std::string& createdAt) {
  SnapshotRecord record;
  record.id = id;
  record.project = "project-stable";
  record.createdAt = createdAt;
  record.captureHash = "capture-stable";
  record.toolchain = "clang-19.1.0";
  record.statsJson = "{}";
  return record;
}

DefectRecord makeDefect(const std::string& id, const std::string& fingerprint) {
  DefectRecord record;
  record.id = id;
  record.snapshotId = "snapshot-" + id;
  record.fingerprint = fingerprint;
  record.checkerId = "KGM-NUL-001";
  record.integrity = 3;
  record.impact = "Medium";
  record.state = "new";
  record.firstSnapshotId = "first-" + id;
  record.lastSnapshotId = "last-" + id;
  record.occurrenceCount = 1;
  return record;
}

} // namespace

TEST(BackendDeterminism, TenRunsStable) {
  std::string expected;
  for (int run = 0; run < 10; ++run) {
    Store store;
    ASSERT_TRUE(store.open()) << store.error;
    auto snapshot = makeSnapshot("snap-" + std::to_string(run),
                                 "2026-12-27T00:00:" + std::to_string(run) + "Z");
    auto first = makeDefect("df-a-" + std::to_string(run), "fp-a");
    auto second = makeDefect("df-b-" + std::to_string(run), "fp-b");
    std::vector<DefectRecord> defects = {first, second};
    if (run % 2 != 0)
      std::reverse(defects.begin(), defects.end());
    ASSERT_TRUE(createSnapshot(store, snapshot, defects)) << store.error;

    auto result = snapshotHash(store, snapshot.id);
    ASSERT_TRUE(result.error.empty()) << result.error;
    ASSERT_EQ(result.hash.size(), 40u);
    if (run == 0) {
      expected = result.hash;
    } else {
      EXPECT_EQ(result.hash, expected) << "run " << run;
    }
  }
}

TEST(BackendDeterminism, RunLocalFieldsIgnored) {
  auto a = makeSnapshot("snap-a", "time-a");
  auto b = makeSnapshot("snap-b", "time-b");
  auto defectA = makeDefect("df-a", "fp-a");
  auto defectB = makeDefect("df-b", "fp-a");
  defectB.snapshotId = "different-snapshot";
  defectB.firstSnapshotId = "different-first";
  defectB.lastSnapshotId = "different-last";

  const std::string first = canonicalSnapshotHash(a, {defectA});
  const std::string second = canonicalSnapshotHash(b, {defectB});
  EXPECT_EQ(first, second);
  EXPECT_EQ(first.size(), 40u);
}

TEST(BackendDeterminism, InsertionOrderStable) {
  auto snapshot = makeSnapshot("snap-order", "time");
  auto z = makeDefect("df-z", "fp-z");
  auto a = makeDefect("df-a", "fp-a");
  std::vector<DefectRecord> records = {z, a};
  const std::string first = canonicalSnapshotHash(snapshot, records);
  std::reverse(records.begin(), records.end());
  const std::string second = canonicalSnapshotHash(snapshot, records);
  EXPECT_EQ(first, second);
}

TEST(BackendDeterminism, DuplicateRecordsPreserved) {
  auto snapshot = makeSnapshot("snap-duplicate", "time");
  auto defect = makeDefect("df-duplicate", "fp-duplicate");
  const std::string one = canonicalSnapshotHash(snapshot, {defect});
  const std::string two = canonicalSnapshotHash(snapshot, {defect, defect});
  EXPECT_NE(one, two); // duplicates are not deduplicated
  EXPECT_EQ(two.size(), 40u);
  EXPECT_EQ(one.size(), 40u);
}

TEST(BackendDeterminism, SemanticChangeChangesHash) {
  auto snapshot = makeSnapshot("snap-change", "time");
  auto original = makeDefect("df-original", "fp-a");
  auto changed = original;
  changed.fingerprint = "fp-b";
  const std::string first = canonicalSnapshotHash(snapshot, {original});
  const std::string second = canonicalSnapshotHash(snapshot, {changed});
  EXPECT_NE(first, second);

  changed = original;
  changed.impact = "High";
  const std::string third = canonicalSnapshotHash(snapshot, {changed});
  EXPECT_NE(first, third);
}

TEST(BackendDeterminism, EmptyFingerprintIgnored) {
  auto snapshot = makeSnapshot("snap-empty-fingerprint", "time");
  auto empty = makeDefect("df-empty", "");
  const std::string withEmpty = canonicalSnapshotHash(snapshot, {empty});
  const std::string withoutRows = canonicalSnapshotHash(snapshot, {});
  EXPECT_EQ(withEmpty, withoutRows);

  auto nonempty = makeDefect("df-nonempty", "fp-a");
  const std::string withRow = canonicalSnapshotHash(snapshot, {nonempty});
  EXPECT_NE(withEmpty, withRow);
}

TEST(BackendDeterminism, MissingSnapshot) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-present", "time");
  ASSERT_TRUE(createSnapshot(store, snapshot, {})) << store.error;

  auto result = snapshotHash(store, "no-such-snapshot");
  EXPECT_NE(result.error.find("not found"), std::string::npos);
  EXPECT_TRUE(result.hash.empty());
}

TEST(BackendDeterminism, ClosedStore) {
  Store store;
  auto result = snapshotHash(store, "snap-closed");
  EXPECT_NE(result.error.find("not open"), std::string::npos);
  EXPECT_TRUE(result.hash.empty());
}
