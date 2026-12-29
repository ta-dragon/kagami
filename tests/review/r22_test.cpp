// docs/review/0001 R22 — build information must reach the analysis (T-82).
#include "review/support.h"

#include "capture/build.h"
#include "capture/command.h"
#include "core/path.h"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace {

std::string q(const std::string& s) { return "\"" + s + "\""; }

std::string count(const std::string& text, const std::string& needle) {
  size_t n = 0;
  for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1))
    ++n;
  return std::to_string(n);
}

/// Null dereference in `name` when MACRO is defined.
std::string guarded(const std::string& macro, const std::string& name) {
  return "#ifdef " + macro + "\nint " + name + "(void){ int *p=0; return *p; }\n#endif\n";
}

struct Project {
  TempDir t;
  std::string db = " --db " + q(t.path("k.db"));
  std::string dir = t.root.generic_string();

  std::string entry(const std::string& file, const std::string& command,
                    const std::string& extra = "") const {
    return "{\"directory\":" + q(dir) + ",\"file\":" + q(file) + ",\"command\":" + q(command) +
           extra + "}";
  }
  CliRun capture(const std::string& entries, const std::string& id = "s1") const {
    const std::string cdb = t.write("compile_commands.json", "[" + entries + "]");
    return runCli("capture --compile-db " + q(cdb) + " --snapshot " + id + db);
  }
  CliRun analyze(const std::string& id = "s1", const std::string& report = "r.json",
                 const std::string& extra = "") const {
    return runCli("analyze " + id + " --out " + q(t.path(report)) + db + extra);
  }
};

bool has(const std::string& text, const std::string& needle) {
  return text.find(needle) != std::string::npos;
}

std::vector<std::string> split(const std::string& command, capture::Quoting quoting) {
  return capture::splitCommand(command, quoting);
}

using Args = std::vector<std::string>;

} // namespace

// The two tests of the review document.
TEST(R22, CompileCommandsJsonIsParsedAsJson) {
  TempDir t;
  const std::string p = t.write(
      "compile_commands.json",
      R"([{"directory":"/w","file":"a.c","arguments":["cc","-DM=\"}\"","-I","my dir","-c","a.c"]},)"
      R"({"directory":"/w","file":"b.c","command":"cc -DB=1 -c b.c"}])");
  const auto db = capture::loadCompileDB(p);
  EXPECT_TRUE(db.error.empty()) << db.error;
  ASSERT_EQ(db.tuToCommand.size(), 2u);
  EXPECT_NE(capture::lookupCommand(db, "b.c").find("-DB=1"), std::string::npos);
  ASSERT_EQ(db.entries.size(), 2u);
  EXPECT_EQ(db.entries[0].arguments, (Args{"cc", "-DM=\"}\"", "-I", "my dir", "-c", "a.c"}));
}

TEST(R22, CaptureCompileDbFeedsFlagsToTheParser) {
  TempDir t;
  const std::string src =
      t.write("a.c", "#ifdef BAD\nint f(void){ int *p=0; return *p; }\n#endif\n");
  const std::string cdb = t.write(
      "compile_commands.json", "[{\"directory\":\"" + t.root.generic_string() + "\",\"file\":\"" +
                                   src + "\",\"command\":\"cc -DBAD -c a.c\"}]");
  const std::string db = " --db \"" + t.path("k.db") + "\"";
  EXPECT_EQ(runCli("capture --compile-db \"" + cdb + "\" --snapshot s1" + db).code, 0);
  const auto r = runCli("analyze s1 --out \"" + t.path("r.json") + "\"" + db);
  EXPECT_NE(slurp(t.path("r.json")).find("KGM-NUL-001"), std::string::npos) << r.out;
}

TEST(R22, CommandStringsAreSplitByTheRulesOfTheirSystem) {
  using capture::Quoting;
  EXPECT_EQ(split(R"(cc -DS="a b" -I'my dir' x\ y.c)", Quoting::Posix),
            (Args{"cc", "-DS=a b", "-Imy dir", "x y.c"}));
  EXPECT_EQ(
      split(R"("C:\Program Files\cl.exe" /DS=\"v\" /I"C:\my dir\\" C:\p\a.c "a""b")",
            Quoting::Windows),
      (Args{R"(C:\Program Files\cl.exe)", "/DS=\"v\"", "/IC:\\my dir\\", R"(C:\p\a.c)", "a\"b"}));
  EXPECT_EQ(capture::quotingFor("cc -c a.c", "/home/w"), Quoting::Posix);
  EXPECT_EQ(capture::quotingFor("cc -c a.c", "C:/w"), Quoting::Windows);
  EXPECT_EQ(capture::quotingFor("clang-cl /c a.c", "/w"), Quoting::Windows);
  // Writing and splitting are inverse.
  const Args args = {"x", "", "a b", "q\"q", "tail\\", "sp \\"};
  EXPECT_EQ(split(capture::joinCommand(args), Quoting::Windows), args);
}

TEST(R22, GccStyleCommandKeepsMeaningAndReportsUnknownOptions) {
  const auto c = capture::toFrontend({"gcc", "-DA", "-D", "B=1", "-UC", "-Iinc", "-isystem", "sys",
                                      "-std=c11", "-O2", "-Wall", "-MD", "-MF", "a.d", "-o", "a.o",
                                      "-fconserve-stack", "-c", "a.c"},
                                     "/w");
  EXPECT_EQ(c.sources, Args{"a.c"});
  EXPECT_EQ(c.output, "a.o");
  EXPECT_EQ(c.standard, "c11");
  EXPECT_EQ(c.ignored, Args{"-fconserve-stack"});
  ASSERT_EQ(c.args.size(), 9u) << capture::joinCommand(c.args);
  EXPECT_EQ((Args{c.args[0], c.args[1], c.args[2], c.args[3], c.args[5]}),
            (Args{"-DA", "-DB=1", "-UC", "-I", "-isystem"}));
  EXPECT_TRUE(has(c.args[4], "/w/inc")) << c.args[4];
  EXPECT_TRUE(capture::toFrontend({"g++", "-c", "a.c"}, "/w").cxx);
  const auto wrapped = capture::toFrontend(
      {"cc", "-Wp,-MD,x.d,-DA", "-Xpreprocessor", "-DB", "-ffunction-sections", "a.c"}, "/w");
  EXPECT_EQ(wrapped.args, (Args{"-DA", "-DB"}));
  EXPECT_TRUE(wrapped.ignored.empty());
}

TEST(R22, ClStyleCommandUsesTheClDriver) {
  const auto c = capture::toFrontend({"C:/VC/bin/Hostx64/x64/cl.exe",
                                      "/nologo",
                                      "/TP",
                                      "-DA",
                                      "/D",
                                      "B#2",
                                      "/Iinc",
                                      "/external:I",
                                      "ext",
                                      "/external:W0",
                                      "/std:c++20",
                                      "/EHsc",
                                      "/Zc:__cplusplus",
                                      "/utf-8",
                                      "/FoCMakeFiles\\a.obj",
                                      "/FdCMakeFiles\\",
                                      "/FS",
                                      "/MDd",
                                      "/Zi",
                                      "/Ob0",
                                      "/Od",
                                      "/RTC1",
                                      "/showIncludes",
                                      "-c",
                                      "a.cpp"},
                                     "C:/w");
  EXPECT_EQ(c.sources, Args{"a.cpp"});
  EXPECT_EQ(c.output, "CMakeFiles\\a.obj");
  EXPECT_EQ(c.standard, "c++20");
  EXPECT_TRUE(c.ignored.empty()) << capture::joinCommand(c.ignored);
  const std::string joined = capture::joinCommand(c.args);
  EXPECT_EQ(c.args.front(), "--driver-mode=cl");
  for (const char* kept : {"/TP", "/DA", "/DB=2", "/IC:/w/inc", "/imsvcC:/w/ext", "/std:c++20",
                           "/EHsc", "/Zc:__cplusplus", "/utf-8", "/MDd"})
    EXPECT_TRUE(has(joined, kept)) << kept << " not in " << joined;
  for (const char* dropped : {"/Fo", "/Fd", "/nologo", "/Zi", "/showIncludes", "/RTC"})
    EXPECT_FALSE(has(joined, dropped)) << dropped << " in " << joined;
}

TEST(R22, ClangClStyleArgumentsReachTheParser) {
  Project p;
  p.t.write("a.cpp", "#include <config.h>\n" + guarded("BAD", "f") + guarded("FROM_HEADER", "g") +
                         "#if __cplusplus < 202002L\n#error standard\n#endif\n");
  p.t.write("my inc/config.h", "#define FROM_HEADER 1\n");
  const auto c = p.capture(p.entry(
      "a.cpp", "clang-cl.exe /nologo /c /DBAD /I\\\"my inc\\\" /std:c++20 /Zc:__cplusplus /EHsc "
               "/utf-8 /Foa.obj a.cpp"));
  ASSERT_EQ(c.code, 0) << c.out;
  const auto r = p.analyze();
  EXPECT_EQ(r.code, 0) << r.out;
  EXPECT_EQ(count(slurp(p.t.path("r.json")), "\"KGM-NUL-001\""), "2") << r.out;
}

TEST(R22, RelativePathsResolveAgainstTheDirectoryAndUtf8Survives) {
  Project p;
  // "dir" is not the current directory of the CLI.
  // TempDir::write takes ANSI paths; write UTF-8 ones here.
  const auto write = [&](const std::string& rel, const std::string& text) {
    const fs::path file = p.t.root / core::toFsPath(rel);
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
  };
  write("ソース/ファイル.c", "#include \"設定.h\"\n" + guarded("ON", "f"));
  write("ヘッダ 置き場/設定.h", "#define ON 1\n");
  const auto c = p.capture("{\"directory\":" + q(p.dir) +
                           ",\"file\":\"ソース/ファイル.c\",\"arguments\":[\"cc\",\"-I\","
                           "\"ヘッダ 置き場\",\"-c\",\"ソース/ファイル.c\"],"
                           "\"output\":\"out/\\u00e9.o\"}");
  ASSERT_EQ(c.code, 0) << c.out;
  const auto r = p.analyze();
  EXPECT_EQ(r.code, 0) << r.out;
  const std::string json = slurp(p.t.path("r.json"));
  EXPECT_TRUE(has(json, "KGM-NUL-001")) << r.out;
  EXPECT_TRUE(has(json, "\"ソース/ファイル.c\"")) << "report paths are project-relative\n" << json;
}

TEST(R22, ResponseFilesAreExpandedNestedAndInUtf16) {
  Project p;
  p.t.write("a.c", guarded("ONE", "f") + guarded("TWO", "g") + guarded("THREE", "h"));
  p.t.write("outer.rsp", "\xEF\xBB\xBF-DONE\r\n@nested/inner.rsp\n");
  std::string wide = "\xFF\xFE";
  for (const char c : std::string("-DTWO \"-DTHREE\""))
    wide += std::string{c, '\0'};
  p.t.write("nested/inner.rsp", "@utf16.rsp\n"); // relative to "directory"
  p.t.write("utf16.rsp", wide);
  const auto c = p.capture(p.entry("a.c", "cc @outer.rsp -c a.c"));
  ASSERT_EQ(c.code, 0) << c.out;
  std::error_code ec;
  fs::remove(p.t.root / "outer.rsp", ec); // expanded at capture time
  const auto r = p.analyze();
  EXPECT_EQ(count(slurp(p.t.path("r.json")), "\"KGM-NUL-001\""), "3") << r.out;
}

TEST(R22, MissingResponseFileIsAnError) {
  Project p;
  p.t.write("a.c", "int x;\n");
  const auto c = p.capture(p.entry("a.c", "cc @nowhere.rsp -c a.c"));
  EXPECT_EQ(c.code, 2) << c.out;
  EXPECT_TRUE(has(c.out, "nowhere.rsp")) << c.out;
}

TEST(R22, MalformedJsonNamesThePosition) {
  Project p;
  const auto r = p.capture("\n  {\"file\": \"a.c\" \"command\": \"cc\"}");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_TRUE(has(r.out, "line 2, column 18")) << r.out;
  const auto typed = p.capture("{\"file\":\"a.c\",\"arguments\":[1]}");
  EXPECT_EQ(typed.code, 2) << typed.out;
  EXPECT_TRUE(has(typed.out, "entry 1")) << typed.out;
}

TEST(R22, EveryConfigurationOfAFileIsAnalyzed) {
  Project p;
  p.t.write("a.c", guarded("DEBUG_BUILD", "f") + guarded("RELEASE_BUILD", "g") +
                       "int shared(void){ int *p=0; return *p; }\n");
  const std::string entries = p.entry("a.c", "cc -DDEBUG_BUILD -o d/a.o -c a.c") + "," +
                              p.entry("a.c", "cc -DRELEASE_BUILD -o r/a.o -c a.c");
  const auto c = p.capture(entries);
  ASSERT_EQ(c.code, 0) << c.out;
  EXPECT_TRUE(has(c.out, "captured: 2 units")) << c.out;
  const auto r = p.analyze();
  EXPECT_EQ(r.code, 0) << r.out;
  // f, g and one merged copy of the shared defect.
  EXPECT_EQ(count(slurp(p.t.path("r.json")), "\"KGM-NUL-001\""), "3") << r.out;
  backend::Store store;
  ASSERT_TRUE(store.open(p.t.path("k.db"))) << store.error;
  const auto units = store.listUnitDetails("s1");
  ASSERT_EQ(units.size(), 2u);
  EXPECT_NE(units[0].id, units[1].id);
  EXPECT_NE(units[0].arguments, units[1].arguments);
}

TEST(R22, PreprocessedSourcesAreCompilationUnits) {
  Project p;
  // `new` is a name in C only, `class` a keyword in C++ only.
  p.t.write("a.i", "# 1 \"a.c\"\nint f(void){ int *new=0; return *new; }\n");
  p.t.write("b.ii", "class C {}; int g(){ int *p=0; return *p; }\n");
  const auto c = p.capture(p.entry("a.i", "cc -c a.i") + "," + p.entry("b.ii", "c++ -c b.ii"));
  ASSERT_EQ(c.code, 0) << c.out;
  EXPECT_TRUE(has(c.out, "captured: 2 units")) << c.out;
  EXPECT_EQ(p.analyze().code, 0);
  EXPECT_EQ(count(slurp(p.t.path("r.json")), "\"KGM-NUL-001\""), "2");
}

TEST(R22, DefectsOfAFailedConfigurationAreUnknownNotFixed) {
  Project p;
  p.t.write("a.c", guarded("DEBUG_BUILD", "f") + "#ifdef BROKEN\n#include \"gone.h\"\n#endif\n");
  const std::string release = p.entry("a.c", "cc -DRELEASE_BUILD -o r/a.o -c a.c");
  ASSERT_EQ(p.capture(p.entry("a.c", "cc -DDEBUG_BUILD -o d/a.o -c a.c") + "," + release).code, 0);
  ASSERT_EQ(p.analyze().code, 0);
  ASSERT_EQ(p.capture(p.entry("a.c", "cc -DBROKEN -o d/a.o -c a.c") + "," + release, "s2").code, 0);
  const auto r = p.analyze("s2", "r2.json");
  EXPECT_EQ(r.code, 2) << r.out;
  EXPECT_TRUE(has(r.out, "a.c [d/a.o]")) << r.out;
  const auto diff = runCli("diff s1...s2 --format json" + p.db);
  EXPECT_EQ(diff.code, 0) << diff.out;
  EXPECT_TRUE(std::regex_search(diff.out, std::regex("\"unknown\"\\s*:\\s*\\[\\s*\\{")))
      << diff.out;
}

TEST(R22, ACapturedSnapshotIsAnalyzedOnce) {
  Project p;
  p.t.write("a.c", guarded("BAD", "f"));
  ASSERT_EQ(p.capture(p.entry("a.c", "cc -DBAD -c a.c")).code, 0);
  // Not analyzed yet: there is nothing to report or compare.
  EXPECT_EQ(runCli("report s1" + p.db).code, 3);
  EXPECT_EQ(runCli("report" + p.db).code, 3);
  p.t.write("other/b.c", "int b;\n");
  ASSERT_EQ(runCli("analyze " + q(p.t.path("other")) + " --snapshot dir1" + p.db).code, 0);
  EXPECT_EQ(runCli("diff dir1...s1" + p.db).code, 3);

  const auto first = p.analyze("latest-captured");
  EXPECT_EQ(first.code, 0) << first.out;
  EXPECT_TRUE(has(first.out, "snapshot: s1")) << first.out;
  // The filled snapshot is the newest analyzed one.
  const auto report = runCli("report latest" + p.db);
  EXPECT_TRUE(has(report.out, "KGM-NUL-001")) << report.out;

  const auto again = p.analyze();
  EXPECT_EQ(again.code, 3) << again.out;
  EXPECT_TRUE(has(again.out, "already analyzed")) << again.out;
  EXPECT_EQ(p.analyze("latest-captured").code, 3);
  const auto copy = p.analyze("s1", "r2.json", " --snapshot s2");
  EXPECT_EQ(copy.code, 0) << copy.out;
  EXPECT_EQ(p.analyze("s1", "r3.json", " --no-store").code, 0);
  EXPECT_TRUE(has(slurp(p.t.path("r3.json")), "KGM-NUL-001"));
}

TEST(R22, SnapshotIdOrDirectoryIsExplicit) {
  Project p;
  const auto missing = p.analyze("no-such-thing");
  EXPECT_EQ(missing.code, 3) << missing.out;
  EXPECT_TRUE(has(missing.out, "not a directory")) << missing.out;
  EXPECT_FALSE(fs::exists(p.t.root / "k.db"));
  p.t.write("a.c", "int a;\n");
  ASSERT_EQ(p.capture(p.entry("a.c", "cc -c a.c"), "latest-captured").code, 3);
  ASSERT_EQ(p.capture(p.entry("a.c", "cc -c a.c")).code, 0);
  EXPECT_EQ(runCli("analyze --captured s1 --no-store --out " + q(p.t.path("x.json")) + p.db).code,
            0);
}

namespace {

#ifdef _WIN32
/// A build script in the project: it runs there, whatever the caller's
/// directory is.
std::string writeScript(const Project& p, const std::string& body) {
  return p.t.write("build.cmd", "@echo off\r\ncd /d \"%~dp0\"\r\n" + body);
}
std::string compile(const std::string& args) { return "call gcc " + args + "\r\n"; }
std::string removeFile(const std::string& file) { return "del " + file + "\r\n"; }
std::string exitWith(int code) { return "exit /b " + std::to_string(code) + "\r\n"; }
const char* const kResponseFile = "-DBAD";
const char* const kWaitASecond = "ping -n 2 127.0.0.1 >nul";
#else
void makeExecutable(const std::string& file) {
  fs::permissions(file, fs::perms::owner_exec, fs::perm_options::add);
}
std::string writeScript(const Project& p, const std::string& body) {
  const std::string file =
      p.t.write("build.sh", "#!/bin/sh\ncd \"$(dirname \"$0\")\" || exit 1\n" + body);
  makeExecutable(file);
  return file;
}
std::string compile(const std::string& args) { return "gcc " + args + "\n"; }
std::string removeFile(const std::string& file) { return "rm " + file + "\n"; }
std::string exitWith(int code) { return "exit " + std::to_string(code) + "\n"; }
// Quoted as only the POSIX rules understand it.
const char* const kResponseFile = "'-DBAD'";
const char* const kWaitASecond = "sleep 1";
#endif

/// A directory with a compiler that does nothing, put on PATH of this process.
struct FakeCompiler {
  TempDir t;
  std::string old = std::getenv("PATH") ? std::getenv("PATH") : "";
  FakeCompiler() {
#ifdef _WIN32
    t.write("gcc.cmd", "@exit /b 0\r\n");
    _putenv_s("PATH", (t.root.string() + ";" + old).c_str());
#else
    // A link, as distributions install compilers: the name must survive.
    makeExecutable(t.write("real-driver", "#!/bin/sh\nexit 0\n"));
    fs::create_symlink(t.root / "real-driver", t.root / "gcc");
    setenv("PATH", (t.root.string() + ":" + old).c_str(), 1);
#endif
  }
  ~FakeCompiler() {
#ifdef _WIN32
    _putenv_s("PATH", old.c_str());
#else
    setenv("PATH", old.c_str(), 1);
#endif
  }
};

/// A script compiling `source` several times, each with its own macro.
std::string buildScript(const Project& p, const std::string& macro, int times,
                        const std::string& tail = "") {
  std::string script;
  for (int i = 0; i < times; ++i)
    script += compile("-D" + macro + " -DN=" + std::to_string(i) + " -c a.c -o a" +
                      std::to_string(i) + ".o");
  return writeScript(p, script + tail);
}

CliRun buildCli(const Project& p, const std::string& script, const std::string& id,
                const std::string& db) {
  return runCli("build --snapshot " + id + db + " --project " + q(p.dir) + " -- " + q(script));
}

} // namespace

TEST(R22, BuildCapturesCompilerCallsAndAnalyzesThem) {
  FakeCompiler compiler;
  Project p;
  p.t.write("a.c", guarded("BAD", "f"));
  p.t.write("flags.rsp", kResponseFile);
  const std::string script =
      writeScript(p, compile("@flags.rsp -c a.c -o a.o") + removeFile("flags.rsp"));
  const auto b = buildCli(p, script, "s1", p.db);
  ASSERT_EQ(b.code, 0) << b.out;
  const auto r = p.analyze();
  EXPECT_TRUE(has(slurp(p.t.path("r.json")), "KGM-NUL-001")) << r.out;
  backend::Store store;
  ASSERT_TRUE(store.open(p.t.path("k.db"))) << store.error;
  const auto units = store.listUnitDetails("s1");
  ASSERT_EQ(units.size(), 1u);
  EXPECT_FALSE(has(units[0].command, "real-driver")) << units[0].command;
}

TEST(R22, FailingBuildForwardsItsExitCode) {
  FakeCompiler compiler;
  Project p;
  p.t.write("a.c", "int a;\n");
  const std::string script = buildScript(p, "X", 1, exitWith(7));
  const auto b = buildCli(p, script, "s1", p.db);
  EXPECT_EQ(b.code, 7) << b.out;
  EXPECT_FALSE(fs::exists(p.t.root / "k.db")) << "nothing stored";
}

TEST(R22, SimultaneousBuildsDoNotMix) {
  FakeCompiler compiler;
  Project a, b;
  a.t.write("a.c", "int a;\n");
  b.t.write("a.c", "int b;\n");
  const std::string sa = buildScript(a, "FROM_A", 12), sb = buildScript(b, "FROM_B", 12);
  const std::string shared = " --db " + q(a.t.path("shared.db"));
  CliRun ra, rb;
  std::thread first([&] { ra = buildCli(a, sa, "a", shared); });
  std::thread second([&] { rb = buildCli(b, sb, "b", shared); });
  first.join();
  second.join();
  ASSERT_EQ(ra.code, 0) << ra.out;
  ASSERT_EQ(rb.code, 0) << rb.out;
  backend::Store store;
  ASSERT_TRUE(store.open(a.t.path("shared.db"))) << store.error;
  for (const std::string id : {"a", "b"}) {
    const auto units = store.listUnitDetails(id);
    EXPECT_EQ(units.size(), 12u) << id;
    for (const auto& unit : units)
      EXPECT_TRUE(has(unit.command, id == "a" ? "-DFROM_A" : "-DFROM_B")) << unit.command;
  }
}

TEST(R22, WrapperDirectoryMayHaveAnyUnicodeName) {
  TempDir t;
  const fs::path dir = t.root / core::toFsPath("道具 é");
  fs::create_directories(dir);
  capture::BuildOptions options;
  // The command is found only if PATH has the wrapper program's directory.
#ifdef _WIN32
  std::ofstream(dir / "kagami.exe") << "x";
  std::ofstream(dir / "kagami_probe.cmd") << "@exit /b 5\n";
  options.wrapperProgram = core::fromFsPath(dir / "kagami.exe");
  options.buildCommand = "kagami_probe.cmd";
#else
  std::ofstream(dir / "kagami") << "x";
  std::ofstream(dir / "kagami_probe") << "#!/bin/sh\nexit 5\n";
  makeExecutable((dir / "kagami_probe").string());
  options.wrapperProgram = core::fromFsPath(dir / "kagami");
  options.buildCommand = "kagami_probe";
#endif
  EXPECT_EQ(capture::runBuild(options).exitCode, 5);
}

TEST(R22, RunBuildLeavesTheParentEnvironmentAlone) {
  Project p;
  capture::BuildOptions options;
  const std::string before = std::getenv("PATH");
  options.wrapperDir = p.t.root.string();
  options.buildCommand = kWaitASecond;
  std::thread run([&] { capture::runBuild(options); });
  std::this_thread::sleep_for(std::chrono::milliseconds(300)); // while the build is running
  EXPECT_EQ(std::getenv("KAGAMI_BUILD_LOG"), nullptr);
  EXPECT_EQ(std::string(std::getenv("PATH")), before);
  run.join();
}
