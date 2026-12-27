// tests/suppress_test.cpp — Backend.Suppress (T-52).

#include "backend/suppress.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace kagami::analysis;
using namespace kagami::backend;

namespace analysis = kagami::analysis;

namespace {

analysis::Defect makeDefect(const std::string& file, int line, const std::string& checker) {
  analysis::Defect defect;
  defect.location.file = file;
  defect.location.line = line;
  defect.location.column = 1;
  defect.checker.id = checker;
  return defect;
}

SuppressionRule makeRule(const std::string& file, int line, const std::string& checker,
                         const std::string& reason) {
  SuppressionRule rule;
  rule.file = file;
  rule.line = line;
  rule.checker = checker;
  rule.reason = reason;
  return rule;
}

SuppressionRecord makeRecord(const std::string& id) {
  SuppressionRecord record;
  record.id = id;
  record.projectId = "project-" + id;
  record.scopeJson = "{\"scope\":\"file\"}";
  record.checkerFilter = "KGM-NUL-001";
  record.reason = "freeze";
  record.createdBy = "taro";
  record.expiresAt = "2027-12-31";
  return record;
}

} // namespace

TEST(BackendSuppress, FileLineCheckerHit) {
  auto defect = makeDefect("src\\a.c", 42, "KGM-NUL-001");
  auto rule = makeRule("src/a.c", 42, "KGM-NUL-001", "freeze");
  auto matches = matchingSuppressionRules(defect, {rule});
  ASSERT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].reason, "freeze");
  std::string reason;
  EXPECT_TRUE(isSuppressed(defect, {rule}, &reason));
  EXPECT_EQ(reason, "freeze");
}

TEST(BackendSuppress, WrongLineMiss) {
  auto defect = makeDefect("src/a.c", 42, "KGM-NUL-001");
  auto rule = makeRule("src/a.c", 41, "KGM-NUL-001", "wrong-line");
  EXPECT_TRUE(matchingSuppressionRules(defect, {rule}).empty());
  EXPECT_FALSE(isSuppressed(defect, {rule}));
}

TEST(BackendSuppress, WrongCheckerMiss) {
  auto defect = makeDefect("src/a.c", 42, "KGM-NUL-001");
  auto rule = makeRule("src/a.c", 42, "KGM-INT-001", "wrong-checker");
  EXPECT_TRUE(matchingSuppressionRules(defect, {rule}).empty());
  EXPECT_FALSE(isSuppressed(defect, {rule}));
}

TEST(BackendSuppress, WrongFileMiss) {
  auto defect = makeDefect("src/a.c", 42, "KGM-NUL-001");
  auto rule = makeRule("src/b.c", 42, "KGM-NUL-001", "wrong-file");
  EXPECT_TRUE(matchingSuppressionRules(defect, {rule}).empty());
  EXPECT_FALSE(isSuppressed(defect, {rule}));
}

TEST(BackendSuppress, WildcardFields) {
  auto defect = makeDefect("src\\a.c", 999, "KGM-OTHER");
  auto any = makeRule("", 0, "", "project");
  auto matches = matchingSuppressionRules(defect, {any});
  ASSERT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].reason, "project");

  auto fileOnly = makeRule("src/a.c", 0, "", "file");
  matches = matchingSuppressionRules(defect, {fileOnly});
  ASSERT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].reason, "file");

  auto lineOnly = makeRule("", 999, "", "line");
  matches = matchingSuppressionRules(defect, {lineOnly});
  ASSERT_EQ(matches.size(), 1u);
  EXPECT_EQ(matches[0].reason, "line");
}

TEST(BackendSuppress, StoreInsertList) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto z = makeRecord("sup-z");
  auto a = makeRecord("sup-a");
  ASSERT_TRUE(store.insertSuppression(z)) << store.error;
  ASSERT_TRUE(store.insertSuppression(a)) << store.error;
  auto rows = store.listSuppressions();
  ASSERT_EQ(rows.size(), 2u) << store.error;
  ASSERT_EQ(rows.size(), 2u);
  EXPECT_EQ(rows[0].id, "sup-a");
  EXPECT_EQ(rows[1].id, "sup-z");
  EXPECT_EQ(rows[0].projectId, a.projectId);
  EXPECT_EQ(rows[0].scopeJson, a.scopeJson);
  EXPECT_EQ(rows[0].checkerFilter, a.checkerFilter);
  EXPECT_EQ(rows[0].reason, a.reason);
  EXPECT_EQ(rows[0].createdBy, a.createdBy);
  EXPECT_EQ(rows[0].expiresAt, a.expiresAt);
}

TEST(BackendSuppress, DuplicateAndClosedStoreErrors) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto record = makeRecord("sup-dup");
  ASSERT_TRUE(store.insertSuppression(record)) << store.error;
  EXPECT_FALSE(store.insertSuppression(record));
  EXPECT_FALSE(store.error.empty());

  Store closed;
  EXPECT_FALSE(closed.insertSuppression(record));
  EXPECT_NE(closed.error.find("not open"), std::string::npos);
  auto rows = closed.listSuppressions();
  EXPECT_TRUE(rows.empty());
  EXPECT_NE(closed.error.find("not open"), std::string::npos);
}

TEST(BackendSuppress, DeterministicRuleMatching) {
  auto defect = makeDefect("src/a.c", 42, "KGM-NUL-001");
  auto z = makeRule("src/a.c", 42, "KGM-NUL-001", "z");
  auto a = makeRule("src/a.c", 42, "KGM-NUL-001", "a");
  std::vector<SuppressionRule> rules = {z, a};
  auto first = matchingSuppressionRules(defect, rules);
  std::reverse(rules.begin(), rules.end());
  auto second = matchingSuppressionRules(defect, rules);
  ASSERT_EQ(first.size(), 2u);
  ASSERT_EQ(second.size(), 2u);
  for (size_t i = 0; i < first.size(); ++i) {
    EXPECT_EQ(first[i].file, second[i].file);
    EXPECT_EQ(first[i].line, second[i].line);
    EXPECT_EQ(first[i].checker, second[i].checker);
    EXPECT_EQ(first[i].reason, second[i].reason);
  }
  EXPECT_EQ(first[0].reason, "a");
  EXPECT_EQ(first[1].reason, "z");
}
