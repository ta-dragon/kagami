// tests/cdb_test.cpp — Capture.CDB (T-45).

#include "capture/cdb.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace kagami::capture;

namespace {

std::filesystem::path testRoot() {
  // One directory per test: ctest runs them in parallel.
  auto p = std::filesystem::temp_directory_path() /
           (std::string("kagami_cdb_test_") +
            ::testing::UnitTest::GetInstance()->current_test_info()->name());
  std::filesystem::remove_all(p);
  std::filesystem::create_directories(p);
  return p;
}

void writeDb(const std::filesystem::path& p, const std::string& content) {
  std::ofstream f(p);
  f << content;
}

} // namespace

TEST(CaptureCdb, ParseCommandForm) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"directory\": \"/proj\",\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c -I include\"\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 1u);
  EXPECT_NE(db.tuToCommand["a.c"].find("clang -c a.c"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, ParseArgumentsForm) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"directory\": \"/proj\",\n"
             "    \"file\": \"b.cpp\",\n"
             "    \"arguments\": [\"clang++\", \"-c\", \"b.cpp\", \"-I\", \"inc\"]\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 1u);
  EXPECT_EQ(db.tuToCommand["b.cpp"], "clang++ -c b.cpp -I inc");
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, LookupHit) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c\"\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_EQ(lookupCommand(db, "a.c"), "clang -c a.c");
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, LookupMiss) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c\"\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_EQ(lookupCommand(db, "nope.c"), "");
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, InvalidJson) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "not json at all\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_FALSE(db.error.empty());
  EXPECT_TRUE(db.tuToCommand.empty());
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, MultipleEntries) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c\"\n"
             "  },\n"
             "  {\n"
             "    \"file\": \"b.cpp\",\n"
             "    \"command\": \"clang++ -c b.cpp\"\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 2u);
  EXPECT_EQ(lookupCommand(db, "a.c"), "clang -c a.c");
  EXPECT_EQ(lookupCommand(db, "b.cpp"), "clang++ -c b.cpp");
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, Determinism) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c\"\n"
             "  }\n"
             "]\n");
  auto db1 = loadCompileDB(p.generic_string());
  auto db2 = loadCompileDB(p.generic_string());
  ASSERT_EQ(db1.tuToCommand.size(), db2.tuToCommand.size());
  for (const auto& [file, cmd] : db1.tuToCommand) {
    auto it = db2.tuToCommand.find(file);
    ASSERT_TRUE(it != db2.tuToCommand.end());
    EXPECT_EQ(it->second, cmd);
  }
  std::filesystem::remove_all(root);
}

TEST(CaptureCdb, MissingFile) {
  auto db = loadCompileDB(
      (std::filesystem::temp_directory_path() / "kagami_no_such_db_12345").generic_string());
  EXPECT_FALSE(db.error.empty());
}

TEST(CaptureCdb, DirectoryIgnored) {
  auto root = testRoot();
  auto p = root / "compile_commands.json";
  writeDb(p, "[\n"
             "  {\n"
             "    \"directory\": \"/proj\",\n"
             "    \"file\": \"a.c\",\n"
             "    \"command\": \"clang -c a.c\"\n"
             "  }\n"
             "]\n");
  auto db = loadCompileDB(p.generic_string());
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 1u);
  EXPECT_EQ(lookupCommand(db, "a.c"), "clang -c a.c");
  std::filesystem::remove_all(root);
}