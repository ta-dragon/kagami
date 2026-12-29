// tests/build_test.cpp — Capture.Build (T-46).

#include "capture/build.h"
#include "capture/cdb.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace kagami::capture;

namespace {

std::filesystem::path makeRoot(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

#ifdef _WIN32
void writeCompiler(const std::filesystem::path& root) {
  // The wrapper log contract is: cwd<TAB>full compiler command.
  writeFile(root / "fake_clang.cmd", "@echo off\r\n"
                                     "echo %CD%\tfake_clang %*>>\"%KAGAMI_BUILD_LOG%\"\r\n");
}

/// One compiler call inside the build script.
std::string compile(const std::string& args) { return "call fake_clang.cmd " + args + "\r\n"; }

const char* const kFail = "exit /b 7\r\n";

void writeBuild(const std::filesystem::path& root, const std::string& body) {
  writeFile(root / "build.cmd", "@echo off\r\n" + body);
}

std::string buildCommandFor(const std::filesystem::path& root) {
  return "cd /d \"" + root.generic_string() + "\" && build.cmd";
}
#else
void writeCompiler(const std::filesystem::path& root) {
  // The wrapper log contract is: cwd<TAB>full compiler command.
  writeFile(root / "fake_clang",
            "#!/bin/sh\n"
            "printf '%s\\tfake_clang %s\\n' \"$PWD\" \"$*\" >>\"$KAGAMI_BUILD_LOG\"\n");
  std::filesystem::permissions(root / "fake_clang", std::filesystem::perms::owner_exec,
                               std::filesystem::perm_options::add);
}

/// One compiler call inside the build script (found through PATH).
std::string compile(const std::string& args) { return "fake_clang " + args + "\n"; }

const char* const kFail = "exit 7\n";

void writeBuild(const std::filesystem::path& root, const std::string& body) {
  writeFile(root / "build.sh", body);
}

std::string buildCommandFor(const std::filesystem::path& root) {
  return "cd \"" + root.generic_string() + "\" && sh ./build.sh";
}
#endif

BuildOptions optionsFor(const std::filesystem::path& root) {
  BuildOptions opts;
  opts.buildCommand = buildCommandFor(root);
  opts.wrapperDir = root.string();
  opts.logPath = (root / "calls.log").string();
  opts.compileDbPath = (root / "compile_commands.json").string();
  return opts;
}

BuildCall call(const std::string& directory, const std::string& command, const std::string& file,
               const std::string& output = "") {
  BuildCall c;
  c.directory = directory;
  c.command = command;
  c.file = file;
  c.output = output;
  return c;
}

} // namespace

TEST(CaptureBuild, RecordsCompilerCalls) {
  auto root = makeRoot("kagami_build_records");
  writeCompiler(root);
  writeBuild(root, compile("-c a.c -o a.o") + compile("-c b.cpp -o b.o"));
  auto opts = optionsFor(root);
  auto result = runBuild(opts);

  ASSERT_EQ(result.calls.size(), 2u) << result.error;
  bool sawA = false, sawB = false;
  for (const BuildCall& c : result.calls) {
    if (c.command.find("a.c") != std::string::npos) {
      EXPECT_EQ(c.file, "a.c");
      EXPECT_EQ(c.output, "a.o");
      sawA = true;
    }
    if (c.command.find("b.cpp") != std::string::npos) {
      EXPECT_EQ(c.file, "b.cpp");
      EXPECT_EQ(c.output, "b.o");
      sawB = true;
    }
  }
  EXPECT_TRUE(sawA);
  EXPECT_TRUE(sawB);
  EXPECT_NE(result.compileDbJson.find("a.c"), std::string::npos);
  EXPECT_NE(result.compileDbJson.find("b.cpp"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureBuild, SkipsNonTuCalls) {
  auto root = makeRoot("kagami_build_non_tu");
  writeCompiler(root);
  writeBuild(root, compile("-c notes.txt -o notes.o"));
  auto opts = optionsFor(root);
  auto result = runBuild(opts);

  ASSERT_EQ(result.calls.size(), 1u) << result.error;
  EXPECT_TRUE(result.calls[0].file.empty());
  EXPECT_EQ(result.compileDbJson, "[]\n");
  EXPECT_NE(result.error.find("no TU"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureBuild, CompileDbDeterministic) {
  std::vector<BuildCall> calls = {
      call("C:/proj", "clang -c z.c -o z.o", "z.c", "z.o"),
      call("C:/proj", "clang -c a.c -o a.o", "a.c", "a.o"),
  };
  const std::string first = compileDbJson(calls);
  std::reverse(calls.begin(), calls.end());
  const std::string second = compileDbJson(calls);
  EXPECT_EQ(first, second);
  const size_t a = first.find("a.c");
  const size_t z = first.find("z.c");
  ASSERT_NE(a, std::string::npos);
  ASSERT_NE(z, std::string::npos);
  EXPECT_LT(a, z); // sorted by file, not by input order
}

TEST(CaptureBuild, EmptyBuildCommand) {
  BuildOptions opts;
  opts.buildCommand = "";
  auto result = runBuild(opts);
  EXPECT_NE(result.error.find("empty build command"), std::string::npos);
  EXPECT_TRUE(result.calls.empty());
  EXPECT_EQ(result.compileDbJson, "[]\n");
}

TEST(CaptureBuild, BuildFailureStillRecords) {
  auto root = makeRoot("kagami_build_failure");
  writeCompiler(root);
  writeBuild(root, compile("-c a.c -o a.o") + kFail);
  auto opts = optionsFor(root);
  auto result = runBuild(opts);

  ASSERT_EQ(result.calls.size(), 1u) << result.error;
  EXPECT_NE(result.exitCode, 0);
  EXPECT_FALSE(result.error.empty());
  EXPECT_NE(result.compileDbJson.find("a.c"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureBuild, CompileDbWriteFailure) {
  auto root = makeRoot("kagami_build_write_failure");
  writeCompiler(root);
  writeBuild(root, compile("-c a.c -o a.o"));
  auto opts = optionsFor(root);
  opts.compileDbPath = (root / "missing" / "compile_commands.json").string();
  auto result = runBuild(opts);

  ASSERT_EQ(result.calls.size(), 1u) << result.error;
  EXPECT_NE(result.error.find("cannot write compile db"), std::string::npos);
  EXPECT_NE(result.compileDbJson.find("a.c"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureBuild, RoundTripWithCdb) {
  auto root = makeRoot("kagami_build_roundtrip");
  writeCompiler(root);
  writeBuild(root, compile("-c a.c -o a.o") + compile("-c b.cpp -o b.o"));
  auto opts = optionsFor(root);
  auto result = runBuild(opts);
  ASSERT_EQ(result.calls.size(), 2u) << result.error;

  auto db = loadCompileDB(opts.compileDbPath);
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 2u);
  EXPECT_NE(lookupCommand(db, "a.c"), "");
  EXPECT_NE(lookupCommand(db, "b.cpp"), "");
  std::filesystem::remove_all(root);
}

TEST(CaptureBuild, NoCompilerCallsIsClean) {
  auto root = makeRoot("kagami_build_no_calls");
  writeCompiler(root);
#ifdef _WIN32
  writeBuild(root, "rem no compiler invocation\r\n");
#else
  writeBuild(root, "# no compiler invocation\n");
#endif
  auto opts = optionsFor(root);
  auto result = runBuild(opts);

  EXPECT_TRUE(result.calls.empty());
  EXPECT_EQ(result.compileDbJson, "[]\n");
  EXPECT_NE(result.error.find("no TU"), std::string::npos);
  std::filesystem::remove_all(root);
}
