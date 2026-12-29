// src/kagami/capture/build.cpp — Capture.Build (T-46).

#include "capture/build.h"

#include "core/path.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <tuple>
#include <utility>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace kagami::capture {

namespace {

std::string getEnv(const char* name) {
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
}

void setEnv(const char* name, const std::string& value) {
#ifdef _WIN32
  _putenv_s(name, value.c_str());
#else
  setenv(name, value.c_str(), 1);
#endif
}

void unsetEnv(const char* name) {
#ifdef _WIN32
  _putenv_s(name, "");
#else
  unsetenv(name);
#endif
}

/// Restore an environment variable when the guard leaves scope.
class EnvRestorer {
 public:
  EnvRestorer(const char* name, const std::string& value) : name_(name) {
    oldValue_ = getEnv(name);
    setEnv(name, value);
  }
  ~EnvRestorer() {
    if (oldValue_.empty())
      unsetEnv(name_.c_str());
    else
      setEnv(name_.c_str(), oldValue_);
  }

 private:
  std::string name_;
  std::string oldValue_;
};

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

std::string jsonEscape(const std::string& s) {
  std::string out;
  const char* hex = "0123456789abcdef";
  for (unsigned char c : s) {
    switch (c) {
    case '\\':
      out += "\\\\";
      break;
    case '"':
      out += "\\\"";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[(c >> 4) & 0xf];
        out += hex[c & 0xf];
      } else {
        out += static_cast<char>(c);
      }
      break;
    }
  }
  return out;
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
    json += "    \"directory\": \"" + jsonEscape(call.directory) + "\",\n";
    json += "    \"file\": \"" + jsonEscape(call.file) + "\",\n";
    json += "    \"command\": \"" + jsonEscape(call.command) + "\"\n";
    json += "  }";
    json += (i + 1 < entries.size()) ? ",\n" : "\n";
  }
  json += "]\n";
  return json;
}

BuildResult runBuild(const BuildOptions& opts) {
  BuildResult result;
  result.compileDbJson = "[]\n";
  if (opts.buildCommand.empty()) {
    result.error = "empty build command";
    return result;
  }

  std::string logPath = opts.logPath;
  if (logPath.empty())
    logPath = core::fromFsPath(std::filesystem::temp_directory_path() / "kagami_build_calls.log");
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

  std::string oldPath = getEnv("PATH");
  std::string path = opts.wrapperDir;
  if (!oldPath.empty()) {
#ifdef _WIN32
    path += ";";
#else
    path += ":";
#endif
    path += oldPath;
  }
  std::unique_ptr<EnvRestorer> pathGuard;
  if (!opts.wrapperDir.empty())
    pathGuard = std::make_unique<EnvRestorer>("PATH", path);
  EnvRestorer logGuard("KAGAMI_BUILD_LOG", logPath);
  std::string cwd;
  const std::filesystem::path cwdPath = std::filesystem::current_path(ec);
  if (!ec)
    cwd = core::fromFsPath(cwdPath);
  EnvRestorer dirGuard("KAGAMI_BUILD_DIR", cwd);

  result.exitCode = std::system(opts.buildCommand.c_str());
#ifndef _WIN32
  // std::system returns a wait status here, not the exit code.
  if (result.exitCode != -1)
    result.exitCode =
        WIFEXITED(result.exitCode) ? WEXITSTATUS(result.exitCode) : 128 + WTERMSIG(result.exitCode);
#endif

  std::ifstream in(log, std::ios::binary);
  if (!in) {
    if (result.error.empty())
      result.error = "cannot read call log " + logPath;
  } else {
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      const size_t tab = line.find('\t');
      if (tab == std::string::npos)
        continue;
      BuildCall call;
      call.directory = normalizePath(line.substr(0, tab));
      call.command = trim(line.substr(tab + 1));
      if (call.command.empty())
        continue;
      const auto tokens = tokenize(call.command);
      for (const std::string& token : tokens) {
        if (isTuSourceToken(token)) {
          call.file = normalizePath(token);
          break;
        }
      }
      call.output = outputFromTokens(tokens);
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
