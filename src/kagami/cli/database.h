// src/kagami/cli/database.h — the project database of the CLI (T-83, R01).
//
// Spec trace: docs/spec/04-interfaces.md §1 (default database), §1.3 (snapshot).
//
// Every command finds its database through defaultDbPath. Only commands that
// write analysis data or settings create it.

#pragma once

#include "analysis/checker.h"
#include "backend/parallel.h"
#include "backend/store.h"

#include <string>
#include <vector>

namespace kagami::report {
struct Report;
}

namespace kagami::cli {

struct AnalyzeOptions;

/// db if given, else <project>/.kagami/kagami.db, where the project is
/// `project`, else `scanDir` (analyze), else the nearest ancestor of the
/// current directory containing .kagami/, else the current directory.
std::string defaultDbPath(const std::string& db, const std::string& project,
                          const std::string& scanDir = {});

/// True for ":memory:" and an existing file.
bool databaseExists(const std::string& path);

/// Open path. create makes the file and its directory; otherwise a missing
/// database is an error. Returns 0, 2 (cannot open) or 3 (missing).
int openDatabase(backend::Store& store, const std::string& path, bool create, std::string& error);

/// Apply the `rules set` choices stored in db, if it exists.
bool applyRuleSettings(const std::string& db, analysis::CheckerRegistry& registry,
                       std::string& error);

/// 0 when `id` is free (empty = generate one), 3 when it is taken or
/// reserved, 2 when the existing database cannot be read.
int checkNewSnapshotId(const std::string& db, const std::string& id, std::string& error);

/// SHA-1 of the file content, "" when it cannot be read.
std::string fileHash(const std::string& path);

/// T-82: a snapshot made by `capture` or `build`.
struct CapturedSnapshot {
  backend::SnapshotRecord snapshot; ///< project = root of the relative paths
  std::vector<backend::CompilationUnitRecord> units;
  bool analyzed = false;
};

/// Load `id` (or "latest-captured": the newest one not analyzed yet).
/// Returns 0, 2 (database error) or 3 (no such captured snapshot).
int loadCaptured(const std::string& db, const std::string& id, CapturedSnapshot& out,
                 std::string& error);

/// Save captured units as a new, not analyzed snapshot (empty id = generated).
/// Unit paths are relative to root. Returns the id, or "" with `error`.
std::string storeCapture(const std::string& db, const std::string& id, const std::string& root,
                         std::vector<backend::CompilationUnitRecord> units, std::string& error);

/// Save one analysis as a snapshot of options.db in a single transaction, then
/// copy the carried history (state, first/last snapshot, occurrence count)
/// into `report`, so that it equals the report built from the database.
/// `full` is the unfiltered report with project-relative paths. With
/// `captured`, the units keep their command lines; without options.snapshotId
/// the captured snapshot itself is filled. Returns the
/// snapshot id, or "" with `error`.
std::string storeAnalysis(const AnalyzeOptions& options, const std::string& root,
                          const analysis::CheckerRegistry& registry,
                          const backend::ParallelResult& analyzed, const report::Report& full,
                          const CapturedSnapshot* captured, report::Report& report,
                          std::string& error);

} // namespace kagami::cli
