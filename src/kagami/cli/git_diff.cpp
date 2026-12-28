// src/kagami/cli/git_diff.cpp — diff hunks from `git diff` (T-75, R26).

#include "cli/git_diff.h"

#include "core/path.h"

#include <climits>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kagami::cli {

namespace {

struct ProcessResult {
  bool started = false;
  int exitCode = -1;
  std::string out;
};

#ifdef _WIN32
/// Quote one argument as the MSVC runtime parses it back.
std::wstring quoteArg(const std::wstring& arg) {
  std::wstring out = L"\"";
  size_t slashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') {
      ++slashes;
      continue;
    }
    out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, L'\\');
  return out + L"\"";
}

/// Run git with stdout captured; stderr is inherited so git explains itself.
ProcessResult runGit(const std::vector<std::string>& args) {
  ProcessResult result;
  // Resolve git on PATH only: CreateProcess would also look in the current
  // directory, which may be the (untrusted) tree being analyzed.
  wchar_t exe[MAX_PATH];
  const wchar_t* searchPath = _wgetenv(L"PATH");
  if (!searchPath || !SearchPathW(searchPath, L"git.exe", nullptr, MAX_PATH, exe, nullptr))
    return result;
  std::wstring command = quoteArg(exe);
  for (const std::string& arg : args)
    command += L" " + quoteArg(core::toFsPath(arg).native());

  SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
  HANDLE readEnd = nullptr, writeEnd = nullptr;
  if (!CreatePipe(&readEnd, &writeEnd, &attributes, 0))
    return result;
  SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.hStdOutput = writeEnd;
  startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
  PROCESS_INFORMATION process{};
  const BOOL ok = CreateProcessW(exe, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                                 &startup, &process);
  CloseHandle(writeEnd);
  if (ok) {
    result.started = true;
    char buffer[4096];
    DWORD count = 0;
    while (ReadFile(readEnd, buffer, sizeof(buffer), &count, nullptr) && count)
      result.out.append(buffer, count);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    result.exitCode = static_cast<int>(code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
  }
  CloseHandle(readEnd);
  return result;
}
#else
ProcessResult runGit(const std::vector<std::string>& args) {
  ProcessResult result;
  int fds[2];
  if (pipe(fds) != 0)
    return result;
  std::vector<char*> argv;
  std::string git = "git";
  argv.push_back(git.data());
  for (const std::string& arg : args)
    argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(fds[1], STDOUT_FILENO);
    close(fds[0]);
    close(fds[1]);
    execvp("git", argv.data());
    _exit(127);
  }
  close(fds[1]);
  if (pid > 0) {
    result.started = true;
    char buffer[4096];
    ssize_t count = 0;
    while ((count = read(fds[0], buffer, sizeof(buffer))) > 0)
      result.out.append(buffer, static_cast<size_t>(count));
    int status = 0;
    waitpid(pid, &status, 0);
    result.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  }
  close(fds[0]);
  return result;
}
#endif

/// Undo git's C-style quoting of unusual paths.
std::string unquote(const std::string& text) {
  if (text.size() < 2 || text.front() != '"' || text.back() != '"')
    return text;
  std::string out;
  for (size_t i = 1; i + 1 < text.size(); ++i) {
    char c = text[i];
    if (c == '\\' && i + 2 < text.size()) {
      c = text[++i];
      if (c >= '0' && c <= '7') {
        int value = c - '0';
        for (int k = 0; k < 2 && i + 2 < text.size(); ++k)
          value = value * 8 + (text[++i] - '0');
        c = static_cast<char>(value);
      } else if (c == 't') {
        c = '\t';
      } else if (c == 'n') {
        c = '\n';
      }
    }
    out += c;
  }
  return out;
}

std::string firstLine(const std::string& text) {
  return text.substr(0, text.find_first_of("\r\n"));
}

} // namespace

std::vector<DiffHunk> parseUnifiedDiff(const std::string& diff, const std::string& root) {
  std::vector<DiffHunk> hunks;
  std::string file;
  bool header = false; // between "diff --git" and the first "@@"
  size_t start = 0;
  while (start < diff.size()) {
    size_t end = diff.find('\n', start);
    if (end == std::string::npos)
      end = diff.size();
    std::string line = diff.substr(start, end - start);
    start = end + 1;
    if (line.rfind("diff --git ", 0) == 0) {
      header = true;
      file.clear();
    } else if (header && line.rfind("+++ ", 0) == 0) {
      std::string name = line.substr(4);
      if (!name.empty() && name.back() == '\t')
        name.pop_back(); // git appends a tab to names containing spaces
      name = unquote(name);
      if (name.rfind("b/", 0) == 0)
        file = root + "/" + name.substr(2);
    } else if (line.rfind("@@ ", 0) == 0) {
      header = false;
      const size_t plus = line.find('+');
      if (file.empty() || plus == std::string::npos)
        continue;
      char* cursor = nullptr;
      const long first = std::strtol(line.c_str() + plus + 1, &cursor, 10);
      const long count = *cursor == ',' ? std::strtol(cursor + 1, nullptr, 10) : 1;
      DiffHunk hunk;
      hunk.file = file;
      // A pure deletion (count 0) sits between lines first and first+1.
      hunk.startLine = static_cast<int>(first > 0 ? first : 1);
      hunk.endLine = static_cast<int>(count > 0 ? first + count - 1 : first + 1);
      hunks.push_back(std::move(hunk));
    }
  }
  return hunks;
}

GitDiffResult gitDiffHunks(const std::string& dir, const std::string& ref) {
  GitDiffResult result;
  if (ref.empty() || ref[0] == '-') {
    result.error = "invalid diff ref: " + ref;
    return result;
  }
  const ProcessResult top = runGit({"-C", dir, "rev-parse", "--show-toplevel"});
  if (!top.started || top.exitCode != 0) {
    result.error = top.started ? "not a git repository: " + dir : "cannot run git";
    return result;
  }
  const std::string root = core::normalizePath(firstLine(top.out));
  // Repository config must not change the output format or start a helper.
  const ProcessResult diff =
      runGit({"-C", dir, "-c", "core.quotepath=off", "-c", "diff.relative=false", "-c",
              "core.fsmonitor=false", "diff", "--unified=0", "--no-color", "--no-ext-diff",
              "--no-textconv", "--src-prefix=a/", "--dst-prefix=b/", ref, "--"});
  if (!diff.started || diff.exitCode != 0) {
    result.error = "git diff failed for ref: " + ref;
    return result;
  }
  result.hunks = parseUnifiedDiff(diff.out, root);
  // git diff omits untracked files; new code must not slip past the gate.
  const ProcessResult untracked = runGit({"-C", root, "-c", "core.fsmonitor=false", "ls-files",
                                          "--others", "--exclude-standard", "-z"});
  if (!untracked.started || untracked.exitCode != 0) {
    result.error = "git ls-files failed";
    return result;
  }
  size_t start = 0;
  while (start < untracked.out.size()) {
    const size_t end = untracked.out.find('\0', start);
    if (end == std::string::npos)
      break;
    DiffHunk hunk;
    hunk.file = root + "/" + untracked.out.substr(start, end - start);
    hunk.startLine = 1;
    hunk.endLine = INT_MAX;
    result.hunks.push_back(std::move(hunk));
    start = end + 1;
  }
  return result;
}

} // namespace kagami::cli
