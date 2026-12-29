// src/kagami/cli/database.cpp — the project database of the CLI (T-83, R01).

#include "cli/database.h"

#include "backend/snapshot.h"
#include "cli/analyze.h"
#include "core/path.h"
#include "core/version.h"
#include "report/json.h"

#ifdef KAGAMI_HAVE_CLANG
#include <clang-c/Index.h>
#endif

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <system_error>

namespace kagami::cli {

namespace {

namespace fs = std::filesystem;

std::string formatUtc(const char* format) {
  const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  char text[32] = {};
  std::strftime(text, sizeof(text), format, &utc);
  return text;
}

std::string newSnapshotId() {
  static const char hex[] = "0123456789abcdef";
  std::random_device random;
  std::string id = "snap-" + formatUtc("%Y%m%d-%H%M%S") + "-";
  unsigned bits = random();
  for (int i = 0; i < 4; ++i, bits >>= 4)
    id += hex[bits & 0xf];
  return id;
}

std::string toolchain() {
  std::string out = "kagami " KAGAMI_VERSION_STRING;
#ifdef KAGAMI_HAVE_CLANG
  const CXString version = clang_getClangVersion();
  out += std::string("; ") + clang_getCString(version);
  clang_disposeString(version);
#endif
  return out;
}

std::string jsonList(const std::vector<std::string>& values) {
  std::string out = "[";
  for (const std::string& value : values) {
    out += out.size() > 1 ? ",\"" : "\"";
    for (char c : value) {
      if (c == '"' || c == '\\')
        out += '\\';
      out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c;
    }
    out += '"';
  }
  return out + "]";
}

std::string diagnosticsJson(const std::vector<core::TuDiagnostic>& diagnostics) {
  std::vector<std::string> lines;
  for (const core::TuDiagnostic& d : diagnostics)
    lines.push_back(core::formatDiagnostic(d));
  return jsonList(lines);
}

/// What shaped the result. Nothing run-local (jobs, output paths, ids).
std::string statsJson(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry,
                      const backend::ParallelResult& analyzed, const report::Report& full) {
  const auto enabled = registry.enabled();
  std::vector<std::string> disabled;
  for (const analysis::Checker* checker : registry.all()) {
    if (std::find(enabled.begin(), enabled.end(), checker) == enabled.end())
      disabled.push_back(checker->meta().id);
  }
  return "{\"tus\":" + std::to_string(analyzed.tus.size()) +
         ",\"incompleteTus\":" + std::to_string(full.incompleteTus.size()) +
         ",\"functions\":" + std::to_string(analyzed.functionsAnalyzed) +
         ",\"defects\":" + std::to_string(full.defectsReported) +
         ",\"budgetExhausted\":" + (analyzed.budgetExhausted ? "true" : "false") +
         ",\"options\":{\"styleOnly\":" + (options.styleOnly ? "true" : "false") +
         ",\"systemHeaders\":" + (options.systemHeaders ? "true" : "false") +
         ",\"extensions\":" + jsonList(options.extensions) +
         ",\"clangArgs\":" + jsonList(options.clangArgs) +
         ",\"disabledCheckers\":" + jsonList(disabled) + "}}";
}

std::vector<backend::CompilationUnitRecord>
unitRecords(const std::string& snapshotId, const std::string& root, const AnalyzeOptions& options,
            const backend::ParallelResult& analyzed, const CapturedSnapshot* captured) {
  std::map<std::string, std::string> cache;
  const auto relative = [&](const std::string& file) -> std::string {
    if (file.empty())
      return file;
    auto [it, inserted] = cache.emplace(file, std::string());
    if (inserted)
      it->second = core::projectRelative(file, root);
    return it->second;
  };
  std::string command;
  for (const std::string& arg : options.clangArgs)
    command += (command.empty() ? "" : " ") + arg;

  std::vector<backend::CompilationUnitRecord> units;
  for (size_t i = 0; i < analyzed.tus.size(); ++i) {
    backend::CompilationUnitRecord unit;
    if (captured) {
      unit = captured->units[analyzed.unitIds[i]];
      unit.includes.clear();
    } else {
      unit.sourcePath = relative(analyzed.tus[i]);
      unit.id = "cu-" + backend::sha1Hex(snapshotId + "\n" + unit.sourcePath).substr(0, 16);
      unit.language = fs::path(core::toFsPath(unit.sourcePath)).extension() == ".c" ? "c" : "c++";
      unit.command = command;
    }
    unit.contentHash = fileHash(analyzed.tus[i]);
    for (const std::string& file : analyzed.unitFiles[i]) {
      if (relative(file) != unit.sourcePath)
        unit.includes.push_back(relative(file));
    }
    unit.status = analyzed.units[i].status;
    unit.diagnostics = analyzed.units[i].diagnostics;
    for (core::TuDiagnostic& diagnostic : unit.diagnostics)
      diagnostic.file = relative(diagnostic.file);
    unit.diagJson = diagnosticsJson(unit.diagnostics);
    units.push_back(std::move(unit));
  }
  return units;
}

} // namespace

std::string fileHash(const std::string& path) {
  std::ifstream in(core::toFsPath(path), std::ios::binary);
  if (!in)
    return "";
  std::ostringstream content;
  content << in.rdbuf();
  return backend::sha1Hex(content.str());
}

namespace {

std::string captureHash(const std::vector<backend::CompilationUnitRecord>& units) {
  std::string out;
  for (const backend::CompilationUnitRecord& unit : units)
    out += unit.sourcePath + "\n" + unit.contentHash + "\n";
  return backend::sha1Hex(out);
}

} // namespace

int loadCaptured(const std::string& db, const std::string& id, CapturedSnapshot& out,
                 std::string& error) {
  if (!databaseExists(db)) {
    error = "'" + id + "' is not a directory, and there is no database at " + db;
    return 3;
  }
  backend::Store store;
  if (openDatabase(store, db, false, error) != 0)
    return 2;
  const std::string wanted = id == "latest-captured" ? store.latestCapturedId() : id;
  bool found = false;
  for (const backend::SnapshotRecord& row : store.listSnapshots()) {
    if (row.id == wanted) {
      out.snapshot = row;
      found = true;
    }
  }
  if (found) {
    out.units = store.listUnitDetails(wanted);
    out.analyzed = !store.isCapturedOnly(wanted);
  }
  if (!store.error.empty()) {
    error = store.error;
    return 2;
  }
  const bool captured = found && !out.units.empty() && !out.units.front().arguments.empty();
  if (!captured) {
    error = id == "latest-captured"
                ? "no captured snapshot that is not analyzed yet; run `kagami capture`"
                : "'" + id + "' is not a directory or a captured snapshot";
    return 3;
  }
  return 0;
}

std::string storeCapture(const std::string& db, const std::string& id, const std::string& root,
                         std::vector<backend::CompilationUnitRecord> units, std::string& error) {
  backend::SnapshotRecord snapshot;
  snapshot.id = id.empty() ? newSnapshotId() : id;
  snapshot.project = root;
  snapshot.createdAt = formatUtc("%Y-%m-%dT%H:%M:%SZ");
  snapshot.toolchain = toolchain();
  snapshot.captureHash = captureHash(units);
  for (backend::CompilationUnitRecord& unit : units) {
    unit.snapshotId = snapshot.id;
    unit.diagJson = "[]";
  }
  backend::Store store;
  if (openDatabase(store, db, true, error) != 0)
    return "";
  if (!backend::saveSnapshot(store, snapshot, {}, units)) {
    error = store.error;
    return "";
  }
  return snapshot.id;
}

std::string defaultDbPath(const std::string& db, const std::string& project,
                          const std::string& scanDir) {
  if (!db.empty())
    return db;
  std::string root = project.empty() ? scanDir : project;
  if (root.empty()) {
    std::error_code ec;
    const fs::path current = fs::current_path(ec);
    root = core::fromFsPath(current);
    for (fs::path dir = current; !dir.empty(); dir = dir.parent_path()) {
      if (fs::is_directory(dir / ".kagami", ec)) {
        root = core::fromFsPath(dir);
        break;
      }
      if (dir == dir.parent_path())
        break;
    }
  }
  return core::normalizePath(root + "/.kagami/kagami.db");
}

bool databaseExists(const std::string& path) {
  std::error_code ec;
  return path == ":memory:" || fs::is_regular_file(core::toFsPath(path), ec);
}

int openDatabase(backend::Store& store, const std::string& path, bool create, std::string& error) {
  if (!databaseExists(path)) {
    if (!create) {
      error = "no database at " + path + "; run `kagami analyze` first (or pass --db/--project)";
      return 3;
    }
    const fs::path parent = core::toFsPath(path).parent_path();
    std::error_code ec;
    if (!parent.empty())
      fs::create_directories(parent, ec);
    if (ec) {
      error = "cannot create the database directory of " + path + ": " + ec.message();
      return 2;
    }
  }
  if (!store.open(path)) {
    error = path + ": " + store.error;
    return 2;
  }
  return 0;
}

bool applyRuleSettings(const std::string& db, analysis::CheckerRegistry& registry,
                       std::string& error) {
  if (!databaseExists(db))
    return true;
  backend::Store store;
  if (openDatabase(store, db, false, error) != 0)
    return false;
  for (const auto& [id, enabled] : store.ruleSettings())
    registry.setEnabled(id, enabled); // a checker this build lacks is ignored
  error = store.error;
  return error.empty();
}

int checkNewSnapshotId(const std::string& db, const std::string& id, std::string& error) {
  if (id == "latest" || id == "latest-captured") {
    error = "'" + id + "' is reserved and cannot be a snapshot id";
    return 3;
  }
  if (!databaseExists(db))
    return 0;
  backend::Store store;
  if (openDatabase(store, db, false, error) != 0)
    return 2;
  const std::vector<std::string> ids = store.snapshotHistory();
  if (!store.error.empty()) {
    error = store.error;
    return 2;
  }
  if (std::find(ids.begin(), ids.end(), id) == ids.end())
    return 0;
  error = "snapshot already exists: " + id;
  return 3;
}

std::string storeAnalysis(const AnalyzeOptions& options, const std::string& root,
                          const analysis::CheckerRegistry& registry,
                          const backend::ParallelResult& analyzed, const report::Report& full,
                          const CapturedSnapshot* captured, report::Report& report,
                          std::string& error) {
  backend::SnapshotRecord snapshot;
  const bool inPlace = captured && options.snapshotId.empty();
  snapshot.id = inPlace                      ? captured->snapshot.id
                : options.snapshotId.empty() ? newSnapshotId()
                                             : options.snapshotId;
  snapshot.project = root;
  snapshot.createdAt = formatUtc("%Y-%m-%dT%H:%M:%SZ");
  snapshot.toolchain = toolchain();
  snapshot.statsJson = statsJson(options, registry, analyzed, full);
  const auto units = unitRecords(snapshot.id, root, options, analyzed, captured);
  snapshot.captureHash = captureHash(units);

  backend::Store store;
  if (openDatabase(store, options.db, true, error) != 0)
    return "";
  if (!(inPlace ? backend::fillSnapshot(store, snapshot, full.results, units)
                : backend::saveSnapshot(store, snapshot, full.results, units))) {
    error = store.error;
    return "";
  }

  std::map<std::string, backend::DefectRecord> saved;
  for (backend::DefectRecord& row : store.listDefects(snapshot.id))
    saved.emplace(row.id, std::move(row));
  if (!store.error.empty()) {
    error = store.error;
    return "";
  }
  for (analysis::AnalysisResult& result : report.results) {
    for (analysis::Defect& defect : result.defects) {
      const auto row = saved.find(defect.id);
      if (row == saved.end())
        continue;
      defect.state = analysis::stringToState(row->second.state);
      defect.firstSnapshot = row->second.firstSnapshotId;
      defect.lastSnapshot = row->second.lastSnapshotId;
      defect.occurrenceCount = row->second.occurrenceCount;
    }
  }
  report::canonicalizeReport(report);
  return snapshot.id;
}

} // namespace kagami::cli
