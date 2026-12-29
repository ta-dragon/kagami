// tests/review/support.cpp — 真理値表テストの本体(1 か所だけで定義する)。
#include "review/support.h"

// 表は rNN_test.cpp 側で KAGAMI_REVIEW_CASES により追加する。
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(Review);

TEST_P(Review, TruthTable) {
  const Case& c = GetParam();
  const auto defects = analyzeSource(c.src, c.ext, c.clangArg);
  const std::string want = std::string("|") + c.checkers + "|";
  const bool hit = std::any_of(defects.begin(), defects.end(), [&](const auto& d) {
    if (want == "|*|")
      return d.checker.id.rfind("KGM-STY-", 0) != 0;
    return want.find("|" + d.checker.name + "|") != std::string::npos;
  });
  EXPECT_EQ(hit, c.expected) << c.src << "\nreported:\n" << describe(defects);
}
