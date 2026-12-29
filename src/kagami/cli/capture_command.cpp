// src/kagami/cli/capture_command.cpp — `kagami capture` and `kagami build`.

#include "cli/capture_command.h"

#include "backend/fingerprint.h"
#include "capture/build.h"
#include "capture/cdb.h"
#include "capture/command.h"
#include "capture/process.h"
#include "cli/database.h"
#include "core/path.h"

#include <algorithm>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace kagami::cli {

namespace {

/// One compiler invocation, response files already expanded.
struct Invocation {
  std::string directory;
  std::string source; ///< as written; empty = the inputs of the command
  std::string output;
  std::vector<std::string> arguments; ///< compiler first
};

struct CaptureOptions {
  std::string db;
  std::string project;
  std::string snapshotId;
};

/// The directory that contains every path ("" if they share none).
std::string commonAncestor(const std::vector<std::string>& files) {
  std::string root;
  for (const std::string& file : files) {
    std::string directory = core::fromFsPath(core::toFsPath(file).parent_path());
    if (root.empty())
      root = directory;
    while (!core::samePath(directory, root) &&
           core::projectRelative(directory, root) == core::absolutePath(directory)) {
      const std::string parent = core::fromFsPath(core::toFsPath(root).parent_path());
      if (parent == root)
        return "";
      root = parent;
    }
  }
  return root;
}

/// --project; else the first of these directories that holds every source: the
/// default project (nearest .kagami/, else the current directory), then each
/// hint (the compile database's directory and its parent); else the common
/// ancestor of the sources.
std::string projectRoot(const std::string& project, const std::vector<std::string>& hints,
                        const std::vector<std::string>& sources) {
  if (!project.empty())
    return core::absolutePath(project);
  const std::string database = defaultDbPath("", "");
  std::vector<std::string> candidates = {
      core::fromFsPath(core::toFsPath(database).parent_path().parent_path())};
  candidates.insert(candidates.end(), hints.begin(), hints.end());
  for (const std::string& candidate : candidates) {
    const auto path = core::toFsPath(candidate);
    if (path == path.root_path())
      continue;
    if (std::all_of(sources.begin(), sources.end(), [&](const std::string& file) {
          return core::projectRelative(file, candidate) != core::absolutePath(file);
        }))
      return core::absolutePath(candidate);
  }
  return commonAncestor(sources);
}

/// Turn invocations into units and store them. Returns an exit code.
int storeInvocations(const std::vector<Invocation>& invocations, const CaptureOptions& options,
                     const std::string& command, const std::vector<std::string>& hints = {}) {
  struct Unit {
    backend::CompilationUnitRecord record;
    std::string key;
  };
  std::vector<Unit> units;
  std::vector<std::string> sources;
  std::set<std::string> seen;
  size_t skipped = 0;
  for (const Invocation& call : invocations) {
    const capture::FrontendCommand frontend = capture::toFrontend(call.arguments, call.directory);
    std::vector<std::string> inputs =
        call.source.empty() ? frontend.sources : std::vector<std::string>{call.source};
    // With -x / /TP / /TC any file name can be a source.
    if (!call.source.empty() && !capture::isSourcePath(call.source) && !frontend.cxx && !frontend.c)
      inputs.clear();
    if (inputs.empty())
      ++skipped;
    for (const std::string& input : inputs) {
      const std::string source = core::absolutePath(input, call.directory);
      // The same file with the same frontend arguments is one unit.
      std::string key = core::pathKey(source);
      for (const std::string& arg : frontend.args)
        key += '\n' + arg;
      if (!seen.insert(key).second)
        continue;
      Unit unit;
      unit.key = std::move(key);
      unit.record.sourcePath = source;
      const auto extension = core::toFsPath(source).extension();
      const bool cFile = extension == ".c" || extension == ".i";
      unit.record.language = frontend.cxx || (!cFile && !frontend.c) ? "c++" : "c";
      unit.record.standard = frontend.standard;
      unit.record.command = capture::joinCommand(call.arguments);
      unit.record.arguments = call.arguments;
      unit.record.directory = call.directory;
      unit.record.output = call.output.empty() ? frontend.output : call.output;
      unit.record.contentHash = fileHash(source);
      sources.push_back(source);
      units.push_back(std::move(unit));
    }
  }
  if (units.empty()) {
    std::cerr << "kagami " << command << ": no C/C++ compilation unit found\n";
    return 2;
  }
  const std::string root = projectRoot(options.project, hints, sources);
  std::sort(units.begin(), units.end(), [](const Unit& a, const Unit& b) { return a.key < b.key; });
  std::vector<backend::CompilationUnitRecord> records;
  for (Unit& unit : units) {
    unit.record.sourcePath = core::projectRelative(unit.record.sourcePath, root);
    std::string identity = unit.record.sourcePath;
    for (const std::string& arg : unit.record.arguments)
      identity += '\n' + arg;
    identity += '\n' + unit.record.directory;
    unit.record.id = "cu-" + backend::sha1Hex(identity).substr(0, 16);
    records.push_back(std::move(unit.record));
  }
  std::string error;
  const size_t count = records.size();
  const std::string id = storeCapture(defaultDbPath(options.db, options.project),
                                      options.snapshotId, root, std::move(records), error);
  if (id.empty()) {
    std::cerr << "kagami " << command << ": cannot save snapshot: " << error << "\n";
    return 2;
  }
  std::cout << "captured: " << count << " units";
  if (skipped)
    std::cout << " (" << skipped << " commands without a C/C++ source skipped)";
  std::cout << "\nproject: " << root << "\nsnapshot: " << id << "\n";
  return 0;
}

/// Fails early when the requested id cannot be used.
int checkId(const CaptureOptions& options, const std::string& command) {
  std::string error;
  const int code =
      checkNewSnapshotId(defaultDbPath(options.db, options.project), options.snapshotId, error);
  if (code != 0)
    std::cerr << "kagami " << command << ": " << error << "\n";
  return code;
}

/// Consume --db/--project/--snapshot. 1 = consumed, 0 = other, -1 = no value.
int commonOption(int& i, int argc, char** argv, CaptureOptions& options) {
  const std::string arg = argv[i];
  std::string* value = arg == "--db"         ? &options.db
                       : arg == "--project"  ? &options.project
                       : arg == "--snapshot" ? &options.snapshotId
                                             : nullptr;
  if (!value)
    return 0;
  if (i + 1 >= argc) {
    std::cerr << "kagami: missing value for " << arg << "\n";
    return -1;
  }
  *value = argv[++i];
  return 1;
}

} // namespace

int cmdCapture(int argc, char** argv) {
  const char* const usage =
      "Usage:\n"
      "  kagami capture --compile-db <PATH> [--snapshot <ID>] [--db <PATH>] [--project <DIR>]\n";
  CaptureOptions options;
  std::string compileDb;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      std::cout << usage;
      return 0;
    }
    if (const int consumed = commonOption(i, argc, argv, options)) {
      if (consumed < 0)
        return 3;
    } else if (arg == "--compile-db" && i + 1 < argc) {
      compileDb = argv[++i];
    } else {
      std::cerr << "kagami capture: unknown option/argument '" << arg << "'\n" << usage;
      return 3;
    }
  }
  if (compileDb.empty()) {
    std::cerr << usage;
    return 3;
  }
  if (const int code = checkId(options, "capture"))
    return code;
  const capture::CompileDB db = capture::loadCompileDB(compileDb);
  if (!db.error.empty()) {
    std::cerr << "kagami capture: " << db.error << "\n";
    return 2;
  }
  std::vector<Invocation> invocations;
  for (const capture::CompileEntry& entry : db.entries) {
    Invocation call{entry.directory, entry.file, entry.output, entry.arguments};
    std::string error;
    if (!capture::expandResponseFiles(call.arguments, call.directory, entry.quoting, error)) {
      std::cerr << "kagami capture: " << entry.file << ": " << error << "\n";
      return 2;
    }
    invocations.push_back(std::move(call));
  }
  const auto directory = core::toFsPath(core::absolutePath(compileDb)).parent_path();
  return storeInvocations(invocations, options, "capture",
                          {core::fromFsPath(directory), core::fromFsPath(directory.parent_path())});
}

int cmdBuild(int argc, char** argv) {
  const char* const usage =
      "Usage:\n"
      "  kagami build [--snapshot <ID>] [--db <PATH>] [--project <DIR>] [--keep-failed]\n"
      "               -- <build command...>\n";
  CaptureOptions options;
  capture::BuildOptions build;
  bool keepFailed = false;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--") {
      build.arguments.assign(argv + i + 1, argv + argc);
      break;
    }
    if (arg == "--help" || arg == "-h") {
      std::cout << usage;
      return 0;
    }
    if (const int consumed = commonOption(i, argc, argv, options)) {
      if (consumed < 0)
        return 3;
    } else if (arg == "--keep-failed") {
      keepFailed = true;
    } else {
      std::cerr << "kagami build: unknown option '" << arg << "' (the build command follows --)\n";
      return 3;
    }
  }
  if (build.arguments.empty()) {
    std::cerr << usage;
    return 3;
  }
  if (const int code = checkId(options, "build"))
    return code;
  build.wrapperProgram = capture::executablePath();
  std::cout.flush();
  const capture::BuildResult result = capture::runBuild(build);
  if (result.exitCode != 0) {
    // The build's own exit code is the command's.
    std::cerr << "kagami build: "
              << (result.exitCode < 0
                      ? result.error
                      : "build command failed with exit code " + std::to_string(result.exitCode))
              << "\n";
    const int code = result.exitCode < 0 ? 2 : result.exitCode;
    if (keepFailed && !result.calls.empty()) {
      std::vector<Invocation> invocations;
      for (const capture::BuildCall& call : result.calls)
        invocations.push_back({call.directory, "", "", call.arguments});
      storeInvocations(invocations, options, "build");
    }
    return code;
  }
  std::vector<Invocation> invocations;
  for (const capture::BuildCall& call : result.calls)
    invocations.push_back({call.directory, "", "", call.arguments});
  if (invocations.empty()) {
    std::cerr << "kagami build: no compiler invocation was captured. Compilers called by full "
                 "path are not seen; use `kagami capture --compile-db` for such builds.\n";
    return 2;
  }
  return storeInvocations(invocations, options, "build");
}

} // namespace kagami::cli
