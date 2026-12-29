// tests/config_test.cpp — Capture.Config (T-44).

#include "capture/config.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace kagami::capture;

namespace {

std::filesystem::path testRoot() {
  // One directory per test: ctest runs them in parallel.
  auto p = std::filesystem::temp_directory_path() /
           (std::string("kagami_config_test_") +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
  std::filesystem::remove_all(p);
  std::filesystem::create_directories(p);
  return p;
}

void writeConfig(const std::filesystem::path& p, const std::string& content) {
  std::ofstream f(p);
  f << content;
}

} // namespace

TEST(CaptureConfig, ParseBasicConfig) {
  auto root = testRoot();
  auto p = root / ".kagami.yaml";
  writeConfig(p, "checkLevel: 2\n"
                 "checkers:\n"
                 "  - KGM-NUL-001: off\n"
                 "  - KGM-INT-001: on\n");
  auto cfg = loadConfig(p.generic_string());
  EXPECT_TRUE(cfg.error.empty()) << cfg.error;
  EXPECT_EQ(cfg.checkLevel, 2);
  ASSERT_EQ(cfg.checkerEnabled.size(), 2u);
  EXPECT_FALSE(cfg.checkerEnabled["KGM-NUL-001"]);
  EXPECT_TRUE(cfg.checkerEnabled["KGM-INT-001"]);
  std::filesystem::remove_all(root);
}

TEST(CaptureConfig, InvalidCheckLevel) {
  auto root = testRoot();
  auto p = root / ".kagami.yaml";
  writeConfig(p, "checkLevel: 9\n");
  auto cfg = loadConfig(p.generic_string());
  EXPECT_FALSE(cfg.error.empty());
  EXPECT_EQ(cfg.checkLevel, 0);
  std::filesystem::remove_all(root);
}

TEST(CaptureConfig, UnknownKeysIgnored) {
  auto root = testRoot();
  auto p = root / ".kagami.yaml";
  writeConfig(p, "unknownKey: foo\nversion: 1\n");
  auto cfg = loadConfig(p.generic_string());
  EXPECT_TRUE(cfg.error.empty()) << cfg.error;
  EXPECT_EQ(cfg.checkLevel, 0);
  std::filesystem::remove_all(root);
}

TEST(CaptureConfig, HierarchyMerge) {
  Config base;
  base.checkLevel = 3;
  base.checkerEnabled["KGM-NUL-001"] = false;

  Config over;
  over.checkLevel = 1;
  over.checkerEnabled["KGM-NUL-001"] = true;

  auto merged = mergeConfigs(base, over);
  EXPECT_EQ(merged.checkLevel, 1);                   // override wins
  EXPECT_TRUE(merged.checkerEnabled["KGM-NUL-001"]); // override wins
}

TEST(CaptureConfig, SuppressionConcatenation) {
  Config base;
  base.suppressions.push_back({"a.c", 12, "KGM-NUL-001"});
  Config over;
  over.suppressions.push_back({"b.c", 20, "KGM-INT-001"});

  auto merged = mergeConfigs(base, over);
  ASSERT_EQ(merged.suppressions.size(), 2u);
  EXPECT_EQ(merged.suppressions[0].file, "a.c");
  EXPECT_EQ(merged.suppressions[1].file, "b.c");
}

TEST(CaptureConfig, MergeDeterminism) {
  Config base;
  base.checkLevel = 3;
  base.checkerEnabled["KGM-NUL-001"] = false;
  base.suppressions.push_back({"a.c", 12, "KGM-NUL-001"});
  Config over;
  over.checkLevel = 1;
  over.checkerEnabled["KGM-INT-001"] = true;
  over.suppressions.push_back({"b.c", 20, "KGM-INT-001"});

  auto m1 = mergeConfigs(base, over);
  auto m2 = mergeConfigs(base, over);
  EXPECT_EQ(m1.checkLevel, m2.checkLevel);
  ASSERT_EQ(m1.checkerEnabled.size(), m2.checkerEnabled.size());
  for (const auto& [id, en] : m1.checkerEnabled) {
    auto it = m2.checkerEnabled.find(id);
    ASSERT_TRUE(it != m2.checkerEnabled.end());
    EXPECT_EQ(it->second, en);
  }
  ASSERT_EQ(m1.suppressions.size(), m2.suppressions.size());
  for (size_t i = 0; i < m1.suppressions.size(); ++i) {
    EXPECT_EQ(m1.suppressions[i].file, m2.suppressions[i].file);
    EXPECT_EQ(m1.suppressions[i].line, m2.suppressions[i].line);
    EXPECT_EQ(m1.suppressions[i].checker, m2.suppressions[i].checker);
  }
}

TEST(CaptureConfig, MissingFile) {
  auto cfg = loadConfig(
      (std::filesystem::temp_directory_path() / "kagami_no_such_cfg_12345").generic_string());
  EXPECT_FALSE(cfg.error.empty());
}

TEST(CaptureConfig, SuppressionParse) {
  auto root = testRoot();
  auto p = root / ".kagami.yaml";
  writeConfig(p, "suppressions:\n"
                 "  - file: foo.c\n"
                 "    line: 12\n"
                 "    checker: KGM-NUL-001\n");
  auto cfg = loadConfig(p.generic_string());
  EXPECT_TRUE(cfg.error.empty()) << cfg.error;
  ASSERT_EQ(cfg.suppressions.size(), 1u);
  EXPECT_EQ(cfg.suppressions[0].file, "foo.c");
  EXPECT_EQ(cfg.suppressions[0].line, 12);
  EXPECT_EQ(cfg.suppressions[0].checker, "KGM-NUL-001");
  std::filesystem::remove_all(root);
}

TEST(CaptureConfig, MultipleSuppressions) {
  auto root = testRoot();
  auto p = root / ".kagami.yaml";
  writeConfig(p, "suppressions:\n"
                 "  - file: a.c\n"
                 "    line: 1\n"
                 "    checker: KGM-NUL-001\n"
                 "  - file: b.c\n"
                 "    line: 2\n"
                 "    checker: KGM-INT-001\n");
  auto cfg = loadConfig(p.generic_string());
  EXPECT_TRUE(cfg.error.empty()) << cfg.error;
  ASSERT_EQ(cfg.suppressions.size(), 2u);
  EXPECT_EQ(cfg.suppressions[0].file, "a.c");
  EXPECT_EQ(cfg.suppressions[1].file, "b.c");
  std::filesystem::remove_all(root);
}