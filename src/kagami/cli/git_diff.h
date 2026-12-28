// src/kagami/cli/git_diff.h — diff hunks from `git diff` (T-75, R26).

#pragma once

#include "cli/analyze.h"

#include <string>
#include <vector>

namespace kagami::cli {

struct GitDiffResult {
  std::vector<DiffHunk> hunks; ///< absolute file paths, new-side line ranges
  std::string error;           ///< nonempty: bad ref, not a repository, ...
};

/// Changed lines of the working tree of dir's repository against ref
/// (`git diff --unified=0 <ref>`), plus untracked files as whole-file hunks.
/// git is started directly (no shell); a ref starting with '-' is rejected.
GitDiffResult gitDiffHunks(const std::string& dir, const std::string& ref);

/// Parse unified diff text; paths are joined to root. Exposed for tests.
std::vector<DiffHunk> parseUnifiedDiff(const std::string& diff, const std::string& root);

} // namespace kagami::cli
