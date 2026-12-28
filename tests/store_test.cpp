// tests/store_test.cpp — Backend.Store (T-49).

#include "backend/store.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace kagami::analysis;
using namespace kagami::backend;

namespace analysis = kagami::analysis;

namespace {

SnapshotRecord makeSnapshot(const std::string& id) {
  SnapshotRecord record;
  record.id = id;
  record.project = "project-" + id;
  record.createdAt = "2026-12-27T00:00:00Z";
  record.captureHash = "capture-" + id;
  record.toolchain = "clang-19.1.0";
  record.statsJson = "{\"tu\":1}";
  return record;
}

DefectRecord makeDefectRecord(const std::string& id, const std::string& snapshotId) {
  DefectRecord record;
  record.id = id;
  record.snapshotId = snapshotId;
  record.fingerprint = "fp-" + id;
  record.checkerId = "KGM-NUL-001";
  record.integrity = 3;
  record.impact = "Medium";
  record.state = "new";
  record.firstSnapshotId = "snap-first";
  record.lastSnapshotId = "snap-last";
  record.occurrenceCount = 2;
  return record;
}

analysis::Defect makeAnalysisDefect(const std::string& id) {
  analysis::Defect defect;
  defect.id = id;
  defect.fingerprint = "fp-" + id;
  defect.checker.id = "KGM-INT-001";
  defect.integrity = 4;
  defect.impact = Impact::High;
  defect.state = DefectState::Confirmed;
  defect.firstSnapshot = "snap-first-" + id;
  defect.lastSnapshot = "snap-last-" + id;
  defect.occurrenceCount = 3;
  return defect;
}

bool hasTable(const std::vector<std::string>& tables, const std::string& name) {
  return std::find(tables.begin(), tables.end(), name) != tables.end();
}

} // namespace

TEST(BackendStore, SchemaCreatesTables) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto tables = store.listTables();
  const char* expected[] = {
      "snapshot", "compilation_unit", "function",   "defect",   "defect_event", "defect_location",
      "rule",     "suppression",      "triage_log", "baseline", "metric",
  };
  for (const char* name : expected)
    EXPECT_TRUE(hasTable(tables, name)) << name;
  EXPECT_GE(tables.size(), 11u);
}

TEST(BackendStore, InsertAndListSnapshots) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto z = makeSnapshot("snap-z");
  auto a = makeSnapshot("snap-a");
  ASSERT_TRUE(store.insertSnapshot(z)) << store.error;
  ASSERT_TRUE(store.insertSnapshot(a)) << store.error;
  auto rows = store.listSnapshots();
  ASSERT_EQ(rows.size(), 2u) << store.error;
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, "snap-a");
  EXPECT_EQ(rows[1].id, "snap-z");
  EXPECT_EQ(rows[0].project, a.project);
  EXPECT_EQ(rows[0].captureHash, a.captureHash);
  EXPECT_EQ(rows[0].statsJson, a.statsJson);
}

TEST(BackendStore, InsertAndListDefects) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto z = makeAnalysisDefect("df-z");
  auto a = makeAnalysisDefect("df-a");
  ASSERT_TRUE(store.ensureSnapshot("snap-z")) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(z, "snap-z")) << store.error;
  ASSERT_TRUE(store.insertDefect(a, "snap-a")) << store.error;

  auto rows = store.listDefects();
  ASSERT_EQ(rows.size(), 2u) << store.error;
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, "df-a");
  EXPECT_EQ(rows[1].id, "df-z");
  EXPECT_EQ(rows[0].checkerId, "KGM-INT-001");
  EXPECT_EQ(rows[0].integrity, 4);
  EXPECT_EQ(rows[0].impact, "High");
  EXPECT_EQ(rows[0].state, "confirmed");
  EXPECT_EQ(rows[0].occurrenceCount, 3);

  auto filtered = store.listDefects("snap-a");
  ASSERT_EQ(filtered.size(), 1u) << store.error;
  EXPECT_EQ(filtered[0].id, "df-a");
  EXPECT_EQ(filtered[0].snapshotId, "snap-a");
}

TEST(BackendStore, DuplicateSnapshotFails) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto record = makeSnapshot("snap-dup");
  ASSERT_TRUE(store.insertSnapshot(record)) << store.error;
  EXPECT_FALSE(store.insertSnapshot(record));
  EXPECT_FALSE(store.error.empty());
  auto rows = store.listSnapshots();
  EXPECT_EQ(rows.size(), 1u);
}

TEST(BackendStore, DuplicateDefectFails) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-dup")) << store.error;
  auto record = makeDefectRecord("df-dup", "snap-dup");
  ASSERT_TRUE(store.insertDefect(record)) << store.error;
  EXPECT_FALSE(store.insertDefect(record));
  EXPECT_FALSE(store.error.empty());
  auto rows = store.listDefects();
  EXPECT_EQ(rows.size(), 1u);
}

TEST(BackendStore, ClosedStoreErrors) {
  Store store;
  auto record = makeSnapshot("snap-closed");
  EXPECT_FALSE(store.insertSnapshot(record));
  EXPECT_NE(store.error.find("not open"), std::string::npos);
  auto rows = store.listSnapshots();
  EXPECT_TRUE(rows.empty());
  EXPECT_NE(store.error.find("not open"), std::string::npos);
}

TEST(BackendStore, OpenFailure) {
  auto root = std::filesystem::temp_directory_path() / "kagami_store_open_failure";
  std::filesystem::remove_all(root);
  Store store;
  EXPECT_FALSE(store.open((root / "missing" / "db.sqlite").string()));
  EXPECT_FALSE(store.error.empty());
}

TEST(BackendStore, FileRoundTripAndDeterministicListing) {
  auto root = std::filesystem::temp_directory_path() / "kagami_store_file";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const std::string dbPath = (root / "db.sqlite").string();

  Store store;
  ASSERT_TRUE(store.open(dbPath)) << store.error;
  auto z = makeSnapshot("snap-z");
  auto a = makeSnapshot("snap-a");
  ASSERT_TRUE(store.insertSnapshot(z)) << store.error;
  ASSERT_TRUE(store.insertSnapshot(a)) << store.error;
  auto defect = makeDefectRecord("df-file", "snap-a");
  ASSERT_TRUE(store.insertDefect(defect)) << store.error;
  store.close();

  Store reopened;
  ASSERT_TRUE(reopened.open(dbPath)) << reopened.error;
  auto first = reopened.listSnapshots();
  ASSERT_EQ(first.size(), 2u) << reopened.error;
  ASSERT_EQ(first.size(), 2u);
  EXPECT_EQ(first[0].id, "snap-a");
  EXPECT_EQ(first[1].id, "snap-z");
  auto second = reopened.listSnapshots();
  ASSERT_EQ(second.size(), first.size());
  for (size_t i = 0; i < first.size(); ++i) {
    EXPECT_EQ(first[i].id, second[i].id);
    EXPECT_EQ(first[i].project, second[i].project);
    EXPECT_EQ(first[i].captureHash, second[i].captureHash);
  }
  auto defects = reopened.listDefects();
  ASSERT_EQ(defects.size(), 1u) << reopened.error;
  EXPECT_EQ(defects[0].id, "df-file");
  reopened.close();
  std::filesystem::remove_all(root);
}
