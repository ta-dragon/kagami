// R06: the corpus must measure accuracy with cases that are really different and
// labels that do not come from the tool's own output (docs/review/0001).
#include "review/support.h"

TEST(R06, CorpusCasesAreStructurallyUnique) {
  std::set<std::string> unique;
  size_t files = 0;
  for (const std::string split : {"dev", "holdout"}) {
    const std::string root = std::string(KAGAMI_P1_FIXTURES_DIR) + "/corpus_eval/" + split;
    for (const auto& e : fs::directory_iterator(root)) {
      const auto ext = e.path().extension();
      if (ext != ".c" && ext != ".cpp")
        continue;
      ++files;
      std::string s = std::regex_replace(slurp(e.path().generic_string()),
                                         std::regex(R"(/\*[^]*?\*/|//[^\n]*)"), "");
      s = std::regex_replace(s, std::regex(R"([0-9]+)"), "N");
      unique.insert(std::regex_replace(s, std::regex(R"(\s+)"), " "));
    }
  }
  EXPECT_GE(unique.size(), 400u) << "files=" << files;
  EXPECT_EQ(unique.size(), files) << "structural duplicates";
}

TEST(R06, LabelsAgreeWithTheIndependentOracle) {
  const std::string file = std::string(KAGAMI_P1_FIXTURES_DIR) + "/corpus/kgm_1020.c";
  // leakBranchGood always leaks when n <= 0, so the labels must include it.
  const auto label = analysis::loadExpected(file);
  std::istringstream in(slurp(file));
  std::string line;
  int no = 0, alloc = 0;
  bool inFn = false;
  while (std::getline(in, line)) {
    ++no;
    inFn = inFn || line.find("leakBranchGood") != std::string::npos;
    if (inFn && !alloc && line.find("malloc") != std::string::npos)
      alloc = no;
  }
  ASSERT_GT(alloc, 0);
  EXPECT_TRUE(
      std::any_of(label.expected.begin(), label.expected.end(),
                  [&](const auto& e) { return e.checker == "KGM-MEM-001" && e.line == alloc; }))
      << "expected KGM-MEM-001 at line " << alloc;
}
