// tests/capture_test.cpp — Capture.Scan (T-43).

#include "capture/capture.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace kagami::capture;

namespace {

std::filesystem::path testRoot() {
  // One directory per test: ctest runs them in parallel.
  auto p = std::filesystem::temp_directory_path() /
           (std::string("kagami_scan_test_") +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
  std::filesystem::remove_all(p);
  std::filesystem::create_directories(p / "sub");
  return p;
}

void writeFile(const std::filesystem::path& p, const std::string& content = "x") {
  std::ofstream f(p);
  f << content;
}

std::vector<std::string> tuPaths(const ScanResult& r) {
  std::vector<std::string> out;
  for (const auto& e : r.entries) {
    if (e.tu)
      out.push_back(e.path);
  }
  return out;
}

bool sortedByPath(const ScanResult& r) {
  for (size_t i = 1; i < r.entries.size(); ++i) {
    if (r.entries[i - 1].path > r.entries[i].path)
      return false;
  }
  return true;
}

} // namespace

TEST(CaptureScan, FindsCAndCpp) {
  auto root = testRoot();
  writeFile(root / "a.c");
  writeFile(root / "b.cpp");
  writeFile(root / "c.h");
  writeFile(root / "d.txt");
  writeFile(root / "sub" / "e.c");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r = scanDir(opts);
  auto tus = tuPaths(r);
  EXPECT_EQ(tus.size(), 3u); // a.c, b.cpp, sub/e.c
  for (const auto& t : tus)
    EXPECT_NE(t.find(".c"), std::string::npos);
  EXPECT_TRUE(sortedByPath(r));
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, SkipsOtherExtensions) {
  auto root = testRoot();
  writeFile(root / "a.c");
  writeFile(root / "c.h");
  writeFile(root / "d.txt");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r = scanDir(opts);
  bool sawHeader = false, sawTxt = false;
  for (const auto& e : r.entries) {
    if (e.path.find("c.h") != std::string::npos) {
      sawHeader = true;
      EXPECT_FALSE(e.tu);
    }
    if (e.path.find("d.txt") != std::string::npos) {
      sawTxt = true;
      EXPECT_FALSE(e.tu);
    }
  }
  EXPECT_TRUE(sawHeader);
  EXPECT_TRUE(sawTxt);
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, ScanSortedDeterministic) {
  auto root = testRoot();
  writeFile(root / "z.c");
  writeFile(root / "a.c");
  writeFile(root / "m.cpp");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r = scanDir(opts);
  EXPECT_TRUE(sortedByPath(r));
  auto tus = tuPaths(r);
  ASSERT_EQ(tus.size(), 3u);
  // Sorted ascending: a.c before m.cpp before z.c.
  EXPECT_NE(tus[0].find("a.c"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, ManifestJson) {
  auto root = testRoot();
  writeFile(root / "a.c");
  writeFile(root / "c.h");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r = scanDir(opts);
  EXPECT_NE(r.manifestJson.find("\"tus\""), std::string::npos);
  EXPECT_NE(r.manifestJson.find("\"skipped\""), std::string::npos);
  EXPECT_NE(r.manifestJson.find("a.c"), std::string::npos);
  EXPECT_NE(r.manifestJson.find("c.h"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, EmptyDir) {
  ScanOptions opts;
  opts.dir = (std::filesystem::temp_directory_path() / "kagami_no_such_dir_12345").generic_string();
  auto r = scanDir(opts);
  EXPECT_TRUE(r.entries.empty());
  EXPECT_TRUE(r.manifestJson.find("\"tus\": [") != std::string::npos);
}

TEST(CaptureScan, CustomExtensions) {
  auto root = testRoot();
  writeFile(root / "a.c");
  writeFile(root / "c.h");

  ScanOptions opts;
  opts.dir = root.generic_string();
  opts.extensions = {".h"};
  auto r = scanDir(opts);
  auto tus = tuPaths(r);
  ASSERT_EQ(tus.size(), 1u);
  EXPECT_NE(tus[0].find("c.h"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, ManifestDeterminism) {
  auto root = testRoot();
  writeFile(root / "a.c");
  writeFile(root / "c.h");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r1 = scanDir(opts);
  auto r2 = scanDir(opts);
  EXPECT_EQ(r1.entries.size(), r2.entries.size());
  ASSERT_EQ(r1.entries.size(), 2u);
  for (size_t i = 0; i < r1.entries.size(); ++i) {
    EXPECT_EQ(r1.entries[i].path, r2.entries[i].path);
    EXPECT_EQ(r1.entries[i].tu, r2.entries[i].tu);
  }
  EXPECT_EQ(r1.manifestJson, r2.manifestJson);
  std::filesystem::remove_all(root);
}

TEST(CaptureScan, RecursiveWalk) {
  auto root = testRoot();
  writeFile(root / "sub" / "e.c");

  ScanOptions opts;
  opts.dir = root.generic_string();
  auto r = scanDir(opts);
  auto tus = tuPaths(r);
  ASSERT_EQ(tus.size(), 1u);
  EXPECT_NE(tus[0].find("sub"), std::string::npos);
  EXPECT_NE(tus[0].find("e.c"), std::string::npos);
  std::filesystem::remove_all(root);
}