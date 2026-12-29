// tests/review/support.h — docs/review/0001 の検出テストの共通部。
//
// 指摘ごとに tests/review/rNN_test.cpp を置く(CMake が自動で拾う)。
// 真理値表の本体 TEST_P(Review, TruthTable) は support.cpp に 1 つだけある。

#pragma once

#include "analysis/corpus.h"
#include "analysis/driver.h"
#include "backend/fingerprint.h"
#include "backend/incremental.h"
#include "backend/snapshot.h"
#include "backend/store.h"
#include "capture/cdb.h"
#include "capture/config.h"
#include "cli/analyze.h"
#include "cli/triage.h"
#include "dashboard/serve.h"
#include "engine/executor.h"
#include "frontend/clang_frontend.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"
#include "midend/range.h"
#include "portable.h"
#include "report/sarif.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace kagami;
namespace fs = std::filesystem;

/// テストごとに独立した一時ディレクトリ。
struct TempDir {
  fs::path root;
  TempDir() {
    static int n = 0;
    const auto* t = ::testing::UnitTest::GetInstance()->current_test_info();
    std::string tag = std::string(t->test_suite_name()) + "_" + t->name();
    std::replace(tag.begin(), tag.end(), '/', '_');
    root = fs::temp_directory_path() /
           ("kagami_" + tag + "_" + std::to_string(testing_support::processId()) + "_" +
            std::to_string(n++));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
  std::string write(const std::string& rel, const std::string& text) const {
    const fs::path p = root / rel;
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
    return p.generic_string();
  }
  std::string path(const std::string& rel) const { return (root / rel).generic_string(); }
};

inline std::string slurp(const std::string& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

/// 既定の全 checker で 1 ファイルを解析し、そのファイル内の defect だけ返す。
inline std::vector<analysis::Defect> analyzeSource(const std::string& src,
                                                   const std::string& ext = "c",
                                                   const char* clangArg = nullptr) {
  TempDir tmp;
  const std::string file = tmp.write("t." + ext, src);
  frontend::ClangFrontend fe;
  frontend::ParseOptions po;
  if (ext != "c")
    po.clangArgs = {"-std=c++20"};
  if (clangArg)
    po.clangArgs.push_back(clangArg);
  auto parsed = fe.parse(file, po);
  EXPECT_TRUE(parsed.ok) << parsed.error;
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  std::vector<analysis::Defect> out;
  for (auto& r : analysis::runAnalysis(parsed.tu, registry).results)
    for (auto& d : r.defects)
      if (fs::path(d.location.file).filename() == fs::path(file).filename())
        out.push_back(d);
  return out;
}

inline std::string describe(const std::vector<analysis::Defect>& ds) {
  std::string s;
  for (const auto& d : ds)
    s += "  " + d.checker.name + " " + d.function + ":" + std::to_string(d.location.line) + "\n";
  return s.empty() ? "  (none)\n" : s;
}

/// kagami を実行し、終了コードと stdout+stderr を返す。
struct CliRun {
  int code = -1;
  std::string out;
};
inline CliRun runCli(const std::string& args) {
  CliRun r;
  r.code = testing_support::runShell("\"" KAGAMI_EXE "\" " + args + " 2>&1", r.out);
  return r;
}

/// 真理値表の 1 行。checkers は "A|B"(いずれか)または "*"(style 以外の全 checker)。
struct Case {
  const char* name;
  const char* ext;
  const char* checkers;
  bool expected; ///< true = 検出すること / false = 報告しないこと
  const char* src;
  const char* clangArg = nullptr; ///< for sources that depend on a target option
};
inline void PrintTo(const Case& c, std::ostream* os) { *os << c.name; }

class Review : public ::testing::TestWithParam<Case> {};

#define KAGAMI_REVIEW_CASES(ID, ...)                                                               \
  static const Case ID##_cases[] = {__VA_ARGS__};                                                  \
  INSTANTIATE_TEST_SUITE_P(ID, Review, ::testing::ValuesIn(ID##_cases),                            \
                           [](const auto& info) { return std::string(info.param.name); })
