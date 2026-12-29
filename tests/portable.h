// tests/portable.h — the few process calls that differ between Windows and POSIX.

#pragma once

#include <cstdio>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kagami::testing_support {

#ifdef _WIN32
inline constexpr const char* kNullDevice = "NUL";
inline int processId() { return _getpid(); }
#else
inline constexpr const char* kNullDevice = "/dev/null";
inline int processId() { return static_cast<int>(getpid()); }
#endif

/// Run a shell command; its stdout is appended to out. Returns the exit code,
/// -1 when it could not be started or did not exit normally.
inline int runShell(const std::string& command, std::string& out) {
#ifdef _WIN32
  // cmd /c strips the outer quotes, which keeps a quoted program path intact.
  FILE* pipe = _popen(("\"" + command + "\"").c_str(), "rb");
#else
  FILE* pipe = popen(command.c_str(), "r");
#endif
  if (!pipe)
    return -1;
  char buf[4096];
  while (const size_t n = fread(buf, 1, sizeof buf, pipe))
    out.append(buf, n);
#ifdef _WIN32
  return _pclose(pipe);
#else
  const int status = pclose(pipe);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

} // namespace kagami::testing_support
