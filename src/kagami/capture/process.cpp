// src/kagami/capture/process.cpp — Windows and POSIX process handling (T-82).

#include "capture/process.h"

#include "capture/command.h"
#include "core/path.h"

#include <cstdlib>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/auxv.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kagami::capture {

namespace {

#ifdef _WIN32
constexpr char kPathSeparator = ';';

std::wstring wide(const std::string& utf8) {
  const int size =
      MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), size);
  return out;
}

std::string narrow(const std::wstring& text) {
  const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                       nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(size > 0 ? size : 0), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                      nullptr, nullptr);
  return out;
}

struct CaseInsensitive {
  bool operator()(const std::wstring& a, const std::wstring& b) const {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
  }
};

std::wstring environmentBlock(const Environment& env) {
  std::map<std::wstring, std::wstring, CaseInsensitive> vars;
  if (wchar_t* block = GetEnvironmentStringsW()) {
    for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
      const std::wstring entry = p;
      const size_t equals = entry.find(L'=', 1); // "=C:=..." entries keep their '='
      if (equals != std::wstring::npos)
        vars[entry.substr(0, equals)] = entry.substr(equals + 1);
    }
    FreeEnvironmentStringsW(block);
  }
  for (const auto& [name, value] : env)
    vars[wide(name)] = wide(value);
  std::wstring out;
  for (const auto& [name, value] : vars) {
    out += name + L"=" + value;
    out += L'\0';
  }
  out += L'\0';
  return out;
}

int launch(const std::string& application, const std::string& commandLine, const Environment& env,
           std::string& error) {
  const std::wstring app = wide(application);
  std::wstring line = wide(commandLine);
  std::wstring block = environmentBlock(env);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(app.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_UNICODE_ENVIRONMENT,
                      block.data(), nullptr, &startup, &process)) {
    error = "cannot start " + application + " (error " + std::to_string(GetLastError()) + ")";
    return -1;
  }
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return static_cast<int>(code);
}

std::string commandInterpreter() {
  const std::string shell = getEnvironment("ComSpec");
  return shell.empty() ? "C:\\Windows\\System32\\cmd.exe" : shell;
}

bool isBatchFile(const std::string& program) {
  const auto ext = core::toFsPath(program).extension().wstring();
  return _wcsicmp(ext.c_str(), L".cmd") == 0 || _wcsicmp(ext.c_str(), L".bat") == 0;
}
#else
constexpr char kPathSeparator = ':';

int launch(const std::string& application, const std::vector<std::string>& args,
           const Environment& env, std::string& error) {
  std::vector<char*> argv;
  for (const std::string& arg : args)
    argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  // Built before fork: a child of a multithreaded process must not allocate.
  std::map<std::string, std::string> vars;
  for (char** entry = environ; *entry; ++entry) {
    const std::string text = *entry;
    const size_t equals = text.find('=');
    if (equals != std::string::npos)
      vars[text.substr(0, equals)] = text.substr(equals + 1);
  }
  for (const auto& [name, value] : env)
    vars[name] = value;
  std::vector<std::string> block;
  for (const auto& [name, value] : vars)
    block.push_back(name + "=" + value);
  std::vector<char*> envp;
  for (std::string& entry : block)
    envp.push_back(entry.data());
  envp.push_back(nullptr);
  const pid_t child = fork();
  if (child == 0) {
    execve(application.c_str(), argv.data(), envp.data());
    _exit(127);
  }
  int status = 0;
  if (child < 0 || waitpid(child, &status, 0) != child) {
    error = "cannot start " + application;
    return -1;
  }
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
#endif

} // namespace

std::string getEnvironment(const std::string& name) {
#ifdef _WIN32
  const std::wstring key = wide(name);
  std::wstring value(32767, L'\0');
  const DWORD size =
      GetEnvironmentVariableW(key.c_str(), value.data(), static_cast<DWORD>(value.size()));
  value.resize(size < value.size() ? size : 0);
  return narrow(value);
#else
  const char* value = std::getenv(name.c_str());
  return value ? value : "";
#endif
}

std::vector<std::string> splitPathList(const std::string& list) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start < list.size()) {
    size_t end = list.find(kPathSeparator, start);
    if (end == std::string::npos)
      end = list.size();
    std::string item = list.substr(start, end - start);
    if (item.size() > 1 && item.front() == '"' && item.back() == '"')
      item = item.substr(1, item.size() - 2);
    if (!item.empty())
      out.push_back(std::move(item));
    start = end + 1;
  }
  return out;
}

std::string joinPathList(const std::vector<std::string>& directories) {
  std::string out;
  for (const std::string& directory : directories)
    out += (out.empty() ? "" : std::string(1, kPathSeparator)) + directory;
  return out;
}

std::string findProgram(const std::string& name, const std::vector<std::string>& directories,
                        const std::vector<std::string>& skip) {
#ifdef _WIN32
  const std::vector<std::string> extensions = {"", ".exe", ".cmd", ".bat"};
#else
  const std::vector<std::string> extensions = {""};
#endif
  const bool hasDirectory = name.find_first_of("/\\") != std::string::npos;
  const bool hasExtension = !core::toFsPath(name).extension().empty();
  for (const std::string& directory : hasDirectory ? std::vector<std::string>{""} : directories) {
    bool skipped = false;
    for (const std::string& other : skip)
      skipped = skipped || core::pathKey(directory) == core::pathKey(other);
    if (skipped)
      continue;
    for (const std::string& extension : extensions) {
#ifdef _WIN32
      if (extension.empty() && !hasExtension)
        continue;
#endif
      const std::string candidate = (directory.empty() ? name : directory + "/" + name) + extension;
      std::error_code ec;
      if (!std::filesystem::is_regular_file(core::toFsPath(candidate), ec))
        continue;
#ifdef _WIN32
      return core::absolutePath(candidate);
#else
      // Links are kept: the name a compiler is started by selects its mode
      // (clang++ -> clang), and a wrapper is a link to this program.
      if (access(candidate.c_str(), X_OK) == 0)
        return core::normalizePath(
            core::fromFsPath(std::filesystem::absolute(core::toFsPath(candidate), ec)));
#endif
    }
  }
  return {};
}

std::string executablePath() {
#ifdef _WIN32
  std::wstring path(32767, L'\0');
  path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
  return core::normalizePath(narrow(path));
#else
  // The path used to start the program; /proc/self/exe would resolve the link
  // by which `kagami build` poses as a compiler.
  std::error_code ec;
  const auto* started = reinterpret_cast<const char*>(getauxval(AT_EXECFN));
  if (!started)
    return core::fromFsPath(std::filesystem::read_symlink("/proc/self/exe", ec));
  return core::normalizePath(
      core::fromFsPath(std::filesystem::absolute(core::toFsPath(started), ec)));
#endif
}

unsigned long processId() {
#ifdef _WIN32
  return GetCurrentProcessId();
#else
  return static_cast<unsigned long>(getpid());
#endif
}

int runProgram(const std::vector<std::string>& args, const Environment& env, std::string& error) {
  if (args.empty()) {
    error = "empty command";
    return -1;
  }
  const auto path = env.find("PATH");
  const std::string program = findProgram(
      args[0], splitPathList(path != env.end() ? path->second : getEnvironment("PATH")));
  if (program.empty()) {
    error = "program not found: " + args[0];
    return -1;
  }
#ifdef _WIN32
  std::string native = program;
  for (char& c : native)
    c = c == '/' ? '\\' : c;
  if (!isBatchFile(native))
    return launch(native, joinCommand(args), env, error);
  // cmd.exe has no escape for these inside quotes.
  std::string line = "\"" + native + "\"";
  for (size_t i = 1; i < args.size(); ++i) {
    if (args[i].find_first_of("\"%\r\n") != std::string::npos) {
      error = "cannot pass this argument to a batch file: " + args[i];
      return -1;
    }
    line += " \"" + args[i] + "\"";
  }
  return launch(commandInterpreter(), "cmd.exe /d /s /c \"" + line + "\"", env, error);
#else
  return launch(program, args, env, error);
#endif
}

int runShell(const std::string& command, const Environment& env, std::string& error) {
#ifdef _WIN32
  return launch(commandInterpreter(), "cmd.exe /d /s /c \"" + command + "\"", env, error);
#else
  return launch("/bin/sh", {"sh", "-c", command}, env, error);
#endif
}

int forwardToProgram(const std::string& program, const std::vector<std::string>& args,
                     std::string& error) {
#ifdef _WIN32
  std::string native = program;
  for (char& c : native)
    c = c == '/' ? '\\' : c;
  if (isBatchFile(native)) {
    std::vector<std::string> all = args;
    all[0] = program;
    return runProgram(all, {}, error);
  }
  // Keep the caller's quoting: replace only the program name.
  const std::string line = narrow(GetCommandLineW());
  size_t end = 0;
  for (bool quoted = false;
       end < line.size() && (quoted || (line[end] != ' ' && line[end] != '\t')); ++end)
    quoted = line[end] == '"' ? !quoted : quoted;
  return launch(native, "\"" + native + "\"" + line.substr(end), {}, error);
#else
  // argv[0] as a full path: a bare name would lead a driver that looks itself
  // up on PATH back to the wrapper.
  std::vector<std::string> all = args;
  all[0] = program;
  return launch(program, all, {}, error);
#endif
}

bool appendLine(const std::string& path, const std::string& line) {
  const std::string data = line + "\n";
#ifdef _WIN32
  const std::wstring file = core::toFsPath(path).wstring();
  for (int attempt = 0; attempt < 100; ++attempt) {
    HANDLE handle = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      const BOOL ok =
          WriteFile(handle, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
      CloseHandle(handle);
      return ok && written == data.size();
    }
    Sleep(10); // another program holds the file without sharing
  }
  return false;
#else
  const int fd = open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT, 0600);
  if (fd < 0)
    return false;
  const bool ok = write(fd, data.data(), data.size()) == static_cast<ssize_t>(data.size());
  close(fd);
  return ok;
#endif
}

} // namespace kagami::capture
