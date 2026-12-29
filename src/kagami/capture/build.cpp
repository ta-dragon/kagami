// src/kagami/capture/build.cpp — Capture.Build (T-46).

#include "capture/build.h"

#include "capture/command.h"
#include "capture/process.h"
#include "core/json_reader.h"
#include "core/path.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <tuple>
#include <utility>

namespace kagami::capture {

namespace {

const char* const kCompilers[] = {"cl", "clang-cl", "clang", "clang++", "gcc", "g++", "cc", "c++"};

/// UTF-8 path with the platform's separators, for PATH.
std::string nativePath(const std::filesystem::path& path) {
  std::string out = core::fromFsPath(path);
#ifdef _WIN32
  std::replace(out.begin(), out.end(), '/', '\\');
#endif
  return out;
}

/// A directory no other run uses, removed with everything in it.
struct RunDirectory {
  std::filesystem::path path;
  RunDirectory() {
    std::random_device random;
    std::error_code ec;
    for (int attempt = 0; attempt < 16; ++attempt) {
      auto candidate =
          std::filesystem::temp_directory_path(ec) /
          ("kagami-build-" + std::to_string(processId()) + "-" + std::to_string(random()));
      if (std::filesystem::create_directory(candidate, ec)) {
        path = candidate;
        return;
      }
    }
  }
  ~RunDirectory() {
    std::error_code ec;
    if (!path.empty())
      std::filesystem::remove_all(path, ec);
  }
};

std::string programName(const std::string& path) {
  std::string name = core::fromFsPath(core::toFsPath(path).filename());
  for (char& c : name)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
    name.resize(name.size() - 4);
  return name;
}

/// Link program as each compiler that exists on PATH.
void makeWrappers(const std::string& program, const std::filesystem::path& directory,
                  const std::vector<std::string>& path, const std::vector<std::string>& skip) {
  std::error_code ec;
  std::filesystem::create_directories(directory, ec);
  for (const char* name : kCompilers) {
    if (findProgram(name, path, skip).empty())
      continue;
#ifdef _WIN32
    const std::filesystem::path wrapper = directory / (std::string(name) + ".exe");
    std::filesystem::create_hard_link(core::toFsPath(program), wrapper, ec);
    if (ec)
      std::filesystem::copy_file(core::toFsPath(program), wrapper, ec);
#else
    std::filesystem::create_symlink(core::toFsPath(program), directory / name, ec);
#endif
  }
}

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos)
    return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

std::string normalizePath(std::string path) {
  path = trim(path);
  if (path.size() >= 2 && ((path.front() == '"' && path.back() == '"') ||
                           (path.front() == '\'' && path.back() == '\'')))
    path = path.substr(1, path.size() - 2);
  std::replace(path.begin(), path.end(), '\\', '/');
  return path;
}

bool isTuExtension(const std::string& path) {
  const std::string ext = core::fromFsPath(core::toFsPath(path).extension());
  return ext == ".c" || ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

/// Simple whitespace tokenizer; quotes are removed (v0 limitation).
std::vector<std::string> tokenize(const std::string& command) {
  std::vector<std::string> tokens;
  std::string current;
  char quote = 0;
  for (char c : command) {
    if (c == '"' || c == '\'') {
      if (!quote)
        quote = c;
      else if (quote == c)
        quote = 0;
      continue;
    }
    if (!quote && std::isspace(static_cast<unsigned char>(c))) {
      if (!current.empty()) {
        tokens.push_back(current);
        current.clear();
      }
      continue;
    }
    current += c;
  }
  if (!current.empty())
    tokens.push_back(current);
  return tokens;
}

bool isTuSourceToken(const std::string& token) {
  if (token.empty() || token.front() == '-' || token.front() == '/')
    return false;
  return isTuExtension(token);
}

std::string outputFromTokens(const std::vector<std::string>& tokens) {
  for (size_t i = 0; i < tokens.size(); ++i) {
    const std::string& token = tokens[i];
    if (token == "-o" && i + 1 < tokens.size())
      return normalizePath(tokens[i + 1]);
    if (token.rfind("-o", 0) == 0 && token.size() > 2)
      return normalizePath(token.substr(2));
    if (token.rfind("/Fo", 0) == 0 && token.size() > 3)
      return normalizePath(token.substr(3));
  }
  return "";
}

struct JsonEntry {
  const BuildCall* call;
};

bool entryLess(const JsonEntry& a, const JsonEntry& b) {
  return std::tie(a.call->file, a.call->command, a.call->directory) <
         std::tie(b.call->file, b.call->command, b.call->directory);
}

} // namespace

std::string compileDbJson(const std::vector<BuildCall>& calls) {
  std::vector<JsonEntry> entries;
  for (const BuildCall& call : calls) {
    if (!call.file.empty() && isTuExtension(call.file))
      entries.push_back({&call});
  }
  std::sort(entries.begin(), entries.end(), entryLess);
  if (entries.empty())
    return "[]\n";

  std::string json = "[\n";
  for (size_t i = 0; i < entries.size(); ++i) {
    const BuildCall& call = *entries[i].call;
    json += "  {\n";
    json += "    \"directory\": " + core::jsonQuote(call.directory) + ",\n";
    json += "    \"file\": " + core::jsonQuote(call.file) + ",\n";
    if (call.arguments.empty()) {
      json += "    \"command\": " + core::jsonQuote(call.command) + "\n";
    } else {
      json += "    \"arguments\": [";
      for (size_t a = 0; a < call.arguments.size(); ++a)
        json += (a ? ", " : "") + core::jsonQuote(call.arguments[a]);
      json += "]\n";
    }
    json += "  }";
    json += (i + 1 < entries.size()) ? ",\n" : "\n";
  }
  json += "]\n";
  return json;
}

namespace {

/// One log line: a JSON record of a wrapper, or "<directory>\t<command>".
bool readCall(const std::string& line, BuildCall& call) {
  core::Json record;
  std::string error;
  if (!line.empty() && line.front() == '{' && core::parseJson(line, record, error)) {
    const core::Json* directory = record.find("directory");
    const core::Json* arguments = record.find("arguments");
    if (!directory || !arguments)
      return false;
    call.directory = core::normalizePath(directory->text);
    for (const core::Json& item : arguments->items)
      call.arguments.push_back(item.text);
    if (call.arguments.empty())
      return false;
    call.command = joinCommand(call.arguments);
    const FrontendCommand frontend = toFrontend(call.arguments, call.directory);
    if (!frontend.sources.empty())
      call.file = core::normalizePath(frontend.sources.front());
    call.output = core::normalizePath(frontend.output);
    return true;
  }
  const size_t tab = line.find('\t');
  if (tab == std::string::npos)
    return false;
  call.directory = normalizePath(line.substr(0, tab));
  call.command = trim(line.substr(tab + 1));
  if (call.command.empty())
    return false;
  const auto tokens = tokenize(call.command);
  for (const std::string& token : tokens) {
    if (isTuSourceToken(token)) {
      call.file = normalizePath(token);
      break;
    }
  }
  call.output = outputFromTokens(tokens);
  return true;
}

} // namespace

std::optional<int> runCompilerWrapper(const std::vector<std::string>& args) {
  const std::string log = getEnvironment("KAGAMI_BUILD_LOG");
  const std::vector<std::string> wrappers = splitPathList(getEnvironment("KAGAMI_WRAPPER_DIRS"));
  if (args.empty() || log.empty() || wrappers.empty())
    return std::nullopt;
  const std::string self = executablePath();
  const std::string directory = core::fromFsPath(core::toFsPath(self).parent_path());
  const bool wrapped = std::any_of(wrappers.begin(), wrappers.end(), [&](const std::string& w) {
    return core::pathKey(w) == core::pathKey(directory);
  });
  const std::string name = programName(self);
  if (!wrapped ||
      std::find(std::begin(kCompilers), std::end(kCompilers), name) == std::end(kCompilers))
    return std::nullopt;

  std::error_code ec;
  const std::string cwd = core::fromFsPath(std::filesystem::current_path(ec));
  const std::string real = findProgram(name, splitPathList(getEnvironment("PATH")), wrappers);
  if (real.empty()) {
    std::cerr << "kagami build: compiler not found: " << name << "\n";
    return 127;
  }

  std::vector<std::string> recorded = args;
  recorded[0] = real;
  std::string error;
  // cl drivers read response files by the Windows rules on every system.
#ifdef _WIN32
  const Quoting quoting = Quoting::Windows;
#else
  const Quoting quoting = isClCommand(recorded) ? Quoting::Windows : Quoting::Posix;
#endif
  expandResponseFiles(recorded, cwd, quoting, error); // kept as @file on failure
  if (isClCommand(recorded)) {
    // cl also takes options and include directories from the environment.
    const auto before = splitCommand(getEnvironment("CL"), Quoting::Windows, false);
    recorded.insert(recorded.begin() + 1, before.begin(), before.end());
    const auto after = splitCommand(getEnvironment("_CL_"), Quoting::Windows, false);
    recorded.insert(recorded.end(), after.begin(), after.end());
    for (const std::string& include : splitPathList(getEnvironment("INCLUDE")))
      recorded.insert(recorded.begin() + 1, "/imsvc" + include);
  }
  std::string record = "{\"directory\":" + core::jsonQuote(cwd) + ",\"arguments\":[";
  for (size_t i = 0; i < recorded.size(); ++i)
    record += (i ? "," : "") + core::jsonQuote(recorded[i]);
  if (!appendLine(log, record + "]}")) {
    std::cerr << "kagami build: cannot write " << log << "\n";
    return 2;
  }

  const int code = forwardToProgram(real, args, error);
  if (!error.empty())
    std::cerr << "kagami build: " << error << "\n";
  return code < 0 && !error.empty() ? 127 : code;
}

BuildResult runBuild(const BuildOptions& opts) {
  BuildResult result;
  result.compileDbJson = "[]\n";
  if (opts.buildCommand.empty() && opts.arguments.empty()) {
    result.error = "empty build command";
    return result;
  }

  const RunDirectory run;
  if (run.path.empty()) {
    result.error = "cannot create a temporary directory";
    return result;
  }
  const std::string logPath =
      opts.logPath.empty() ? core::fromFsPath(run.path / "calls.log") : opts.logPath;
  std::error_code ec;
  const std::filesystem::path log = core::toFsPath(logPath);
  if (!log.parent_path().empty())
    std::filesystem::create_directories(log.parent_path(), ec);
  {
    std::ofstream clear(log, std::ios::binary | std::ios::trunc);
    if (!clear) {
      result.error = "cannot open call log " + logPath;
      return result;
    }
  }

  std::vector<std::string> path = splitPathList(getEnvironment("PATH"));
  std::vector<std::string> wrappers = splitPathList(getEnvironment("KAGAMI_WRAPPER_DIRS"));
  if (!opts.wrapperDir.empty())
    path.insert(path.begin(), opts.wrapperDir);
  if (!opts.wrapperProgram.empty()) {
    const std::filesystem::path bin = run.path / "bin";
    makeWrappers(opts.wrapperProgram, bin, path, wrappers);
    wrappers.push_back(core::fromFsPath(bin));
    path.insert(path.begin(), nativePath(bin));
    // Last: only so that a wrapper finds the libraries next to the program.
    path.push_back(nativePath(core::toFsPath(opts.wrapperProgram).parent_path()));
  }
  Environment env;
  env["PATH"] = joinPathList(path);
  env["KAGAMI_BUILD_LOG"] = logPath;
  env["KAGAMI_BUILD_DIR"] = core::fromFsPath(std::filesystem::current_path(ec));
  env["KAGAMI_WRAPPER_DIRS"] = joinPathList(wrappers);

  std::string runError;
  result.exitCode = opts.arguments.empty() ? runShell(opts.buildCommand, env, runError)
                                           : runProgram(opts.arguments, env, runError);
  if (!runError.empty())
    result.error = runError;

  std::ifstream in(log, std::ios::binary);
  if (!in) {
    if (result.error.empty())
      result.error = "cannot read call log " + logPath;
  } else {
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      BuildCall call;
      if (readCall(line, call))
        result.calls.push_back(std::move(call));
    }
  }

  std::sort(result.calls.begin(), result.calls.end(), [](const BuildCall& a, const BuildCall& b) {
    return std::tie(a.directory, a.command, a.file) < std::tie(b.directory, b.command, b.file);
  });
  result.compileDbJson = compileDbJson(result.calls);

  if (result.exitCode != 0 && result.error.empty())
    result.error = "build command failed";
  bool hasTu = false;
  for (const BuildCall& call : result.calls) {
    if (!call.file.empty())
      hasTu = true;
  }
  if (!hasTu && result.error.empty())
    result.error = "no TU entries";

  if (!opts.compileDbPath.empty()) {
    std::ofstream out(core::toFsPath(opts.compileDbPath), std::ios::binary | std::ios::trunc);
    if (!out) {
      if (result.error.empty())
        result.error = "cannot write compile db " + opts.compileDbPath;
    } else {
      out << result.compileDbJson;
      if (!out && result.error.empty())
        result.error = "cannot write compile db " + opts.compileDbPath;
    }
  }
  return result;
}

} // namespace kagami::capture
