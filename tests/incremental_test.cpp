// tests/incremental_test.cpp — Backend.Incremental (T-53).

#include "backend/fingerprint.h"
#include "backend/incremental.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace kagami::backend;

namespace {

std::filesystem::path makeRoot(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

IncrementalOptions optionsFor(const std::filesystem::path& root,
                              const std::string& snapshotId = "incremental-v0") {
  IncrementalOptions options;
  options.dir = root.generic_string();
  options.snapshotId = snapshotId;
  return options;
}

bool hasPath(const std::vector<std::string>& paths, const std::string& fragment) {
  for (const std::string& path : paths) {
    if (path.find(fragment) != std::string::npos)
      return true;
  }
  return false;
}

} // namespace

TEST(BackendIncremental, IncrementalLifecycle) {
  auto root = makeRoot("kagami_incremental_lifecycle");
  writeFile(root / "a.c", "int a(void){return 1;}");
  writeFile(root / "b.cpp", "int b(void){return 2;}");
  writeFile(root / "notes.txt", "ignore");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto options = optionsFor(root);

  auto first = incrementalScan(store, options);
  ASSERT_TRUE(first.error.empty()) << first.error;
  EXPECT_EQ(first.changed.size(), 2u);
  EXPECT_TRUE(first.unchanged.empty());

  auto second = incrementalScan(store, options);
  ASSERT_TRUE(second.error.empty()) << second.error;
  EXPECT_TRUE(second.changed.empty());
  EXPECT_EQ(second.unchanged.size(), 2u);

  writeFile(root / "a.c", "int a(void){return 3;}");
  auto third = incrementalScan(store, options);
  ASSERT_TRUE(third.error.empty()) << third.error;
  ASSERT_EQ(third.changed.size(), 1u);
  EXPECT_TRUE(hasPath(third.changed, "a.c"));
  ASSERT_EQ(third.unchanged.size(), 1u);
  EXPECT_TRUE(hasPath(third.unchanged, "b.cpp"));
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, EmptyDirectory) {
  auto root = makeRoot("kagami_incremental_empty");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto options = optionsFor(root / "no-such-dir");
  auto result = incrementalScan(store, options);
  EXPECT_NE(result.error.find("no TU"), std::string::npos);
  EXPECT_TRUE(result.changed.empty());
  EXPECT_TRUE(result.unchanged.empty());
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, ClosedStore) {
  auto root = makeRoot("kagami_incremental_closed");
  writeFile(root / "a.c", "int a(void){return 1;}");
  Store store;
  auto options = optionsFor(root);
  auto result = incrementalScan(store, options);
  EXPECT_NE(result.error.find("not open"), std::string::npos);
  EXPECT_TRUE(result.changed.empty());
  EXPECT_TRUE(result.unchanged.empty());
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, DeterministicScan) {
  auto root = makeRoot("kagami_incremental_deterministic");
  writeFile(root / "a.c", "int a(void){return 1;}");
  writeFile(root / "b.cpp", "int b(void){return 2;}");
  Store firstStore, secondStore;
  ASSERT_TRUE(firstStore.open()) << firstStore.error;
  ASSERT_TRUE(secondStore.open()) << secondStore.error;
  auto options = optionsFor(root, "deterministic");

  auto first1 = incrementalScan(firstStore, options);
  auto first2 = incrementalScan(secondStore, options);
  ASSERT_TRUE(first1.error.empty()) << first1.error;
  ASSERT_TRUE(first2.error.empty()) << first2.error;
  EXPECT_EQ(first1.changed, first2.changed);
  EXPECT_EQ(first1.unchanged, first2.unchanged);

  auto second1 = incrementalScan(firstStore, options);
  auto second2 = incrementalScan(secondStore, options);
  ASSERT_TRUE(second1.error.empty()) << second1.error;
  ASSERT_TRUE(second2.error.empty()) << second2.error;
  EXPECT_EQ(second1.changed, second2.changed);
  EXPECT_EQ(second1.unchanged, second2.unchanged);
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, FileStoreRoundTrip) {
  auto root = makeRoot("kagami_incremental_file");
  auto source = root / "src";
  writeFile(source / "a.c", "int a(void){return 1;}");
  writeFile(source / "b.cpp", "int b(void){return 2;}");
  const std::string dbPath = (root / "db.sqlite").string();
  Store store;
  ASSERT_TRUE(store.open(dbPath)) << store.error;
  auto options = optionsFor(source, "file-snapshot");
  auto first = incrementalScan(store, options);
  ASSERT_TRUE(first.error.empty()) << first.error;
  ASSERT_EQ(first.changed.size(), 2u);
  store.close();

  Store reopened;
  ASSERT_TRUE(reopened.open(dbPath)) << reopened.error;
  auto second = incrementalScan(reopened, options);
  ASSERT_TRUE(second.error.empty()) << second.error;
  EXPECT_TRUE(second.changed.empty());
  EXPECT_EQ(second.unchanged.size(), 2u);
  reopened.close();
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, NonTuIgnored) {
  auto root = makeRoot("kagami_incremental_non_tu");
  writeFile(root / "notes.txt", "not a TU");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto options = optionsFor(root);
  auto result = incrementalScan(store, options);
  EXPECT_NE(result.error.find("no TU"), std::string::npos);
  EXPECT_TRUE(result.changed.empty());
  EXPECT_TRUE(result.unchanged.empty());
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, ContentHashStored) {
  auto root = makeRoot("kagami_incremental_hash");
  writeFile(root / "a.c", "abc");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto options = optionsFor(root, "hash-test");
  auto result = incrementalScan(store, options);
  ASSERT_TRUE(result.error.empty()) << result.error;
  auto rows = store.listCompilationUnits("hash-test");
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].contentHash, sha1Hex("abc"));
  EXPECT_EQ(rows[0].language, "c");
  std::filesystem::remove_all(root);
}

TEST(BackendIncremental, SnapshotIsolation) {
  auto rootA = makeRoot("kagami_incremental_snap_a");
  auto rootB = makeRoot("kagami_incremental_snap_b");
  writeFile(rootA / "a.c", "int a(void){return 1;}");
  writeFile(rootB / "b.cpp", "int b(void){return 2;}");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto optionsA = optionsFor(rootA, "snap-a");
  auto optionsB = optionsFor(rootB, "snap-b");
  auto resultA = incrementalScan(store, optionsA);
  auto resultB = incrementalScan(store, optionsB);
  ASSERT_TRUE(resultA.error.empty()) << resultA.error;
  ASSERT_TRUE(resultB.error.empty()) << resultB.error;

  auto rowsA = store.listCompilationUnits("snap-a");
  ASSERT_EQ(rowsA.size(), 1u) << store.error;
  EXPECT_NE(rowsA[0].sourcePath.find("a.c"), std::string::npos);
  EXPECT_EQ(rowsA[0].snapshotId, "snap-a");
  auto rowsB = store.listCompilationUnits("snap-b");
  ASSERT_EQ(rowsB.size(), 1u) << store.error;
  EXPECT_NE(rowsB[0].sourcePath.find("b.cpp"), std::string::npos);
  EXPECT_EQ(rowsB[0].snapshotId, "snap-b");
  std::filesystem::remove_all(rootA);
  std::filesystem::remove_all(rootB);
}
