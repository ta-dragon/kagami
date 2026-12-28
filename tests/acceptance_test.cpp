// tests/acceptance_test.cpp — T-71 roadmap acceptance record and incremental budget.
//
// Spec trace: docs/spec/05-roadmap.md §3.2 (full <= 15 min, one-file
// incremental <= 60 s); docs/impl/0003 T-71. The normal CTest path uses a
// small two-TU lifecycle; the real OSS full/incremental measurements are
// recorded by tools/acceptance-bench.ps1 in docs/impl/acceptance-t71.csv.

#include "backend/incremental.h"
#include "backend/store.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace kagami::backend;

namespace {

void writeAcceptanceFile(const std::filesystem::path& path, const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

std::string trimText(const std::string& text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
    return {};
  const size_t last = text.find_last_not_of(" \t\r\n");
  return text.substr(first, last - first + 1);
}

std::vector<std::string> splitCsv(const std::string& line) {
  std::vector<std::string> cells;
  size_t start = 0;
  for (;;) {
    const size_t comma = line.find(',', start);
    if (comma == std::string::npos) {
      cells.push_back(trimText(line.substr(start)));
      break;
    }
    cells.push_back(trimText(line.substr(start, comma - start)));
    start = comma + 1;
  }
  return cells;
}

} // namespace

TEST(Acceptance, IncrementalBudget) {
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() / "kagami_t71_incremental_budget";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  writeAcceptanceFile(root / "a.c", "int a(void) { return 1; }\n");
  writeAcceptanceFile(root / "b.cpp", "int b(void) { return 2; }\n");

  Store store;
  const std::string db = (root / "acceptance.sqlite").string();
  ASSERT_TRUE(store.open(db)) << store.error;
  IncrementalOptions options;
  options.dir = root.generic_string();
  options.snapshotId = "t71-incremental-budget";

  auto first = incrementalScan(store, options);
  ASSERT_TRUE(first.error.empty()) << first.error;
  ASSERT_EQ(first.changed.size(), 2u);
  auto unchanged = incrementalScan(store, options);
  ASSERT_TRUE(unchanged.error.empty()) << unchanged.error;
  ASSERT_EQ(unchanged.unchanged.size(), 2u);

  writeAcceptanceFile(root / "a.c", "int a(void) { return 3; }\n");
  const auto start = std::chrono::steady_clock::now();
  auto changed = incrementalScan(store, options);
  const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - start)
                             .count();
  ASSERT_TRUE(changed.error.empty()) << changed.error;
  EXPECT_EQ(changed.changed.size(), 1u);
  EXPECT_EQ(changed.unchanged.size(), 1u);
  EXPECT_LE(elapsedMs, 60000) << "incremental_ms=" << elapsedMs;

  auto stable = incrementalScan(store, options);
  ASSERT_TRUE(stable.error.empty()) << stable.error;
  EXPECT_TRUE(stable.changed.empty());
  EXPECT_EQ(stable.unchanged.size(), 2u);
  store.close();
  std::filesystem::remove_all(root);
}

TEST(Acceptance, RecordedBudgets) {
  const std::filesystem::path record =
      std::filesystem::path(KAGAMI_P1_FIXTURES_DIR).parent_path().parent_path().parent_path() /
      "docs/impl/acceptance-t71.csv";
  std::ifstream input(record.string());
  ASSERT_TRUE(input.good()) << "missing acceptance record: " << record.string();

  bool sawFullLimit = false;
  bool sawIncrementalLimit = false;
  size_t rows = 0;
  std::string line;
  while (std::getline(input, line)) {
    line = trimText(line);
    if (line == "# full_limit_ms=900000") {
      sawFullLimit = true;
      continue;
    }
    if (line == "# incremental_limit_ms=60000") {
      sawIncrementalLimit = true;
      continue;
    }
    if (line.empty() || line[0] == '#' || line.rfind("project,", 0) == 0)
      continue;

    const std::vector<std::string> cells = splitCsv(line);
    ASSERT_EQ(cells.size(), 5u) << "bad acceptance row: " << line;
    const unsigned long long fullMs = std::stoull(cells[1]);
    const unsigned long long incrementalMs = std::stoull(cells[2]);
    EXPECT_LE(fullMs, 900000ull) << cells[0] << " full_ms=" << fullMs;
    EXPECT_LE(incrementalMs, 60000ull) << cells[0] << " incremental_ms=" << incrementalMs;
    EXPECT_EQ(cells[3], "true") << cells[0] << " full_pass";
    EXPECT_EQ(cells[4], "true") << cells[0] << " incremental_pass";
    ++rows;
  }
  EXPECT_TRUE(sawFullLimit) << "full limit missing from record";
  EXPECT_TRUE(sawIncrementalLimit) << "incremental limit missing from record";
  EXPECT_GE(rows, 2u) << "acceptance project rows=" << rows;
}
