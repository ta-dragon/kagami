// KAGAMI — sample parse regression (Phase 0 acceptance).
//
// Parses every sample TU and asserts the frontend survives:
//   - samples/*.c|cpp            internal fixtures
//   - samples/fuzz/*             fuzz seed corpus (also mutation sources)
//   - samples/external/zlib/*    zlib TUs   (tools/fetch-samples.ps1)
//   - samples/external/sqlite    sqlite3 amalgamation (parse stress)
// External samples are git-ignored; missing ones are skipped.

#include "frontend/clang_frontend.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

std::string samplesDir() {
#ifdef KAGAMI_SAMPLES_DIR
  return KAGAMI_SAMPLES_DIR;
#else
  return "samples";
#endif
}

struct SampleCase {
  std::string path;
  std::vector<std::string> clangArgs;
};

std::vector<SampleCase> collectSamples() {
  std::vector<SampleCase> out;

  // Internal fixtures.
  for (const char* name : {"c_basic.c", "cpp17.cpp", "broken.c"}) {
    fs::path p = fs::path(samplesDir()) / name;
    if (fs::exists(p))
      out.push_back({p.string(), {}});
  }

  // Fuzz seed corpus.
  fs::path fuzzDir = fs::path(samplesDir()) / "fuzz";
  if (fs::exists(fuzzDir)) {
    for (const auto& e : fs::directory_iterator(fuzzDir)) {
      if (!e.is_regular_file())
        continue;
      std::string ext = e.path().extension().string();
      if (ext == ".c" || ext == ".cpp")
        out.push_back({e.path().string(), {}});
    }
  }

  // zlib TUs (top level only).
  fs::path zlibDir = fs::path(samplesDir()) / "external" / "zlib";
  if (fs::exists(zlibDir)) {
    for (const auto& e : fs::directory_iterator(zlibDir)) {
      if (e.is_regular_file() && e.path().extension() == ".c")
        out.push_back({e.path().string(), {"-I" + zlibDir.string()}});
    }
  }

  // cJSON.
  fs::path cjsonDir = fs::path(samplesDir()) / "external" / "cjson";
  if (fs::exists(cjsonDir / "cJSON.c")) {
    for (const char* name : {"cJSON.c", "cJSON_Utils.c"}) {
      if (fs::exists(cjsonDir / name))
        out.push_back({(cjsonDir / name).string(), {"-I" + cjsonDir.string()}});
    }
  }

  // sqlite amalgamation — gated: a single Debug parse of the 250k-line TU
  // takes ~25-35 min / ~7.5 GB. Set KAGAMI_FULL_SAMPLES=1 to include it
  // (manual/staged runs; CI keeps the fast set).
  fs::path sqlDir = fs::path(samplesDir()) / "external" / "sqlite";
  if (fs::exists(sqlDir / "sqlite3.c") && std::getenv("KAGAMI_FULL_SAMPLES"))
    out.push_back({(sqlDir / "sqlite3.c").string(), {"-I" + sqlDir.string()}});

  std::sort(out.begin(), out.end(),
            [](const SampleCase& a, const SampleCase& b) { return a.path < b.path; });
  return out;
}

class SampleTest : public ::testing::TestWithParam<SampleCase> {};

TEST_P(SampleTest, ParsesWithDeclarations) {
  const SampleCase& c = GetParam();
  kagami::frontend::ClangFrontend fe;
  kagami::frontend::ParseOptions opts;
  opts.clangArgs = c.clangArgs;
  opts.keepGoing = true;

  auto res = fe.parse(c.path, opts);
  ASSERT_TRUE(res.ok) << c.path << ": " << res.error;
  ASSERT_NE(res.tu.root, nullptr);

  int nodes = res.tu.arena ? res.tu.arena->nodeCount() : 0;
  EXPECT_GT(nodes, 10) << c.path << ": suspiciously small IR";

  // broken.c is the error-recovery fixture.
  std::string base = fs::path(c.path).filename().string();
  if (base == "broken.c")
    EXPECT_GE(res.tu.diagnostics.size(), 1u);
}

INSTANTIATE_TEST_SUITE_P(Samples, SampleTest, ::testing::ValuesIn(collectSamples()),
                         [](const ::testing::TestParamInfo<SampleCase>& info) {
                           std::string name = fs::path(info.param.path).stem().string();
                           for (char& c : name)
                             if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_')
                               c = '_';
                           return name;
                         });

} // namespace