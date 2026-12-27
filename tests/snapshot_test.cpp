// tests/snapshot_test.cpp — Backend.Snapshot (T-51).

#include "backend/snapshot.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami::backend;

namespace {

SnapshotRecord makeSnapshot(const std::string& id) {
  SnapshotRecord record;
  record.id = id;
  record.project = "project-" + id;
  record.createdAt = "2026-12-27T00:00:00Z";
  record.captureHash = "capture-" + id;
  record.toolchain = "clang-19.1.0";
  record.statsJson = "{}";
  return record;
}

DefectRecord makeDefect(const std::string& fingerprint, const std::string& id) {
  DefectRecord record;
  record.id = id;
  record.fingerprint = fingerprint;
  record.checkerId = "KGM-NUL-001";
  record.integrity = 3;
  record.impact = "Medium";
  record.state = "new";
  record.occurrenceCount = 1;
  return record;
}

} // namespace

TEST(BackendSnapshot, CreateAndList) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-1");
  auto first = makeDefect("fp-b", "df-b");
  auto second = makeDefect("fp-a", "df-a");
  ASSERT_TRUE(createSnapshot(store, snapshot, {first, second})) << store.error;

  auto snapshots = store.listSnapshots();
  ASSERT_EQ(snapshots.size(), 1u) << store.error;
  EXPECT_EQ(snapshots[0].id, "snap-1");
  auto rows = store.listDefects("snap-1");
  ASSERT_EQ(rows.size(), 2u) << store.error;
  for (const DefectRecord& row : rows) {
    EXPECT_EQ(row.snapshotId, "snap-1");
    EXPECT_EQ(row.firstSnapshotId, "snap-1");
    EXPECT_EQ(row.lastSnapshotId, "snap-1");
  }
}

TEST(BackendSnapshot, CompareAddedFixed) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto base = makeSnapshot("snap-base");
  auto target = makeSnapshot("snap-target");
  auto commonBase = makeDefect("fp-common", "df-common-base");
  auto fixed = makeDefect("fp-fixed", "df-fixed");
  auto commonTarget = makeDefect("fp-common", "df-common-target");
  auto added = makeDefect("fp-added", "df-added");
  ASSERT_TRUE(createSnapshot(store, base, {commonBase, fixed})) << store.error;
  ASSERT_TRUE(createSnapshot(store, target, {commonTarget, added})) << store.error;

  auto diff = compareSnapshots(store, "snap-base", "snap-target");
  ASSERT_TRUE(diff.error.empty()) << diff.error;
  ASSERT_EQ(diff.added.size(), 1u);
  EXPECT_EQ(diff.added[0].fingerprint, "fp-added");
  ASSERT_EQ(diff.fixed.size(), 1u);
  EXPECT_EQ(diff.fixed[0].fingerprint, "fp-fixed");
}

TEST(BackendSnapshot, CompareSameSnapshotClean) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-same");
  ASSERT_TRUE(createSnapshot(store, snapshot, {})) << store.error;
  auto diff = compareSnapshots(store, "snap-same", "snap-same");
  EXPECT_TRUE(diff.error.empty()) << diff.error;
  EXPECT_TRUE(diff.added.empty());
  EXPECT_TRUE(diff.fixed.empty());
}

TEST(BackendSnapshot, CompareMissingSnapshot) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto target = makeSnapshot("snap-target");
  ASSERT_TRUE(createSnapshot(store, target, {})) << store.error;
  auto diff = compareSnapshots(store, "no-such", "snap-target");
  EXPECT_NE(diff.error.find("not found"), std::string::npos);
  EXPECT_TRUE(diff.added.empty());
  EXPECT_TRUE(diff.fixed.empty());
}

TEST(BackendSnapshot, DuplicateSnapshotRollsBack) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-dup");
  auto defect = makeDefect("fp-1", "df-1");
  ASSERT_TRUE(createSnapshot(store, snapshot, {defect})) << store.error;
  EXPECT_FALSE(createSnapshot(store, snapshot, {defect}));
  EXPECT_FALSE(store.error.empty());
  store.error.clear();
  auto rows = store.listDefects("snap-dup");
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].id, "df-1");
}

TEST(BackendSnapshot, DefectFailureRollsBack) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-rollback");
  auto first = makeDefect("fp-1", "df-dupe");
  auto second = makeDefect("fp-2", "df-dupe");
  EXPECT_FALSE(createSnapshot(store, snapshot, {first, second}));
  EXPECT_FALSE(store.error.empty());
  store.error.clear();
  EXPECT_TRUE(store.listSnapshots().empty());
  EXPECT_TRUE(store.listDefects("snap-rollback").empty());
}

TEST(BackendSnapshot, ClosedStoreCreateFails) {
  Store store;
  auto snapshot = makeSnapshot("snap-closed");
  EXPECT_FALSE(createSnapshot(store, snapshot, {}));
  EXPECT_NE(store.error.find("not open"), std::string::npos);
}

TEST(BackendSnapshot, DeterministicCompareOrdering) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto base = makeSnapshot("snap-base-order");
  auto target = makeSnapshot("snap-target-order");
  auto fixedZ = makeDefect("fp-z-fixed", "df-z-fixed");
  auto fixedA = makeDefect("fp-a-fixed", "df-a-fixed");
  auto addedZ = makeDefect("fp-z-added", "df-z-added");
  auto addedA = makeDefect("fp-a-added", "df-a-added");
  ASSERT_TRUE(createSnapshot(store, base, {fixedZ, fixedA})) << store.error;
  ASSERT_TRUE(createSnapshot(store, target, {addedZ, addedA})) << store.error;

  auto diff = compareSnapshots(store, "snap-base-order", "snap-target-order");
  ASSERT_TRUE(diff.error.empty()) << diff.error;
  ASSERT_EQ(diff.added.size(), 2u);
  ASSERT_EQ(diff.fixed.size(), 2u);
  EXPECT_EQ(diff.added[0].fingerprint, "fp-a-added");
  EXPECT_EQ(diff.added[1].fingerprint, "fp-z-added");
  EXPECT_EQ(diff.fixed[0].fingerprint, "fp-a-fixed");
  EXPECT_EQ(diff.fixed[1].fingerprint, "fp-z-fixed");
}
