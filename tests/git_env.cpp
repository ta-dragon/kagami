// Some tests make a git repository and commit to it. With GIT_DIR and its like
// in the environment (a git hook, a wrapper script) those commands would write
// to the surrounding repository instead, so they are dropped before any test.
#include <cstdlib>
#include <initializer_list>

namespace {
[[maybe_unused]] const bool kGitEnvironmentCleared = [] {
  for (const char* name : {"GIT_DIR", "GIT_WORK_TREE", "GIT_COMMON_DIR", "GIT_INDEX_FILE",
                           "GIT_OBJECT_DIRECTORY", "GIT_PREFIX"}) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
  }
  return true;
}();
} // namespace
