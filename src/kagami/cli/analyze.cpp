// src/kagami/cli/analyze.cpp — kagami analyze CLI (T-59/T-62/T-63/T-67/T-68).

#include "cli/analyze.h"

#include "backend/parallel.h"
#include "capture/command.h"
#include "checkers/engine_log.h"
#include "cli/database.h"
#include "cli/git_diff.h"
#include "core/path.h"
#include "engine/external_models.h"
#include "report/html.h"
#include "report/json.h"
#include "report/sarif.h"

#include "checkers/api_checkers.h"
#include "checkers/backward_buffer_overflow.h"
#include "checkers/buffer_contract.h"
#include "checkers/compare_before_assign.h"
#include "checkers/dead_code.h"
#include "checkers/dead_error_check.h"
#include "checkers/delete_mismatch.h"
#include "checkers/deref_after_null.h"
#include "checkers/div_by_zero.h"
#include "checkers/double_free.h"
#include "checkers/endless.h"
#include "checkers/forward_buffer_overflow.h"
#include "checkers/int_overflow.h"
#include "checkers/invalid_free.h"
#include "checkers/leak.h"
#include "checkers/lock_usage.h"
#include "checkers/null_arith.h"
#include "checkers/null_assign_then_check.h"
#include "checkers/null_forward.h"
#include "checkers/null_returns.h"
#include "checkers/off_by_one.h"
#include "checkers/reachable_assert.h"
#include "checkers/realloc_misuse.h"
#include "checkers/redundant_assignment.h"
#include "checkers/resource_leak.h"
#include "checkers/self_assignment.h"
#include "checkers/shift_problem.h"
#include "checkers/statement_mistakes.h"
#include "checkers/switch_flow.h"
#include "checkers/taint_checkers.h"
#include "checkers/truncated_conversion.h"
#include "checkers/uninit_member.h"
#include "checkers/uninit_ptr.h"
#include "checkers/uninit_scalar.h"
#include "checkers/unused_function.h"
#include "checkers/unused_variable.h"
#include "checkers/use_after_free.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace kagami::cli {

namespace {

template <typename Checker> bool addDefaultChecker(analysis::CheckerRegistry& registry) {
  return registry.add(std::make_unique<Checker>());
}

template <typename... Checkers> bool addDefaultCheckers(analysis::CheckerRegistry& registry) {
  bool ok = true;
  // initializer_list evaluation is left-to-right: every registration is
  // attempted, while ok retains the first failure. The pack order is fixed.
  (void)std::initializer_list<int>{(ok = addDefaultChecker<Checkers>(registry) && ok, 0)...};
  return ok;
}

std::string tuSummary(const std::vector<core::TuRecord>& tus) {
  std::string out;
  for (const core::TuRecord& tu : tus) {
    out += "TU " + std::string(core::tuStatusName(tu.status)) + ": " + tu.file;
    out += tu.configuration.empty() ? "\n" : " [" + tu.configuration + "]\n";
    if (!tu.diagnostics.empty())
      out += "  " + core::formatDiagnostic(tu.diagnostics.front()) + "\n";
    if (tu.diagnostics.size() > 1)
      out += "  (" + std::to_string(tu.diagnostics.size() - 1) + " more diagnostics)\n";
  }
  return out;
}

/// Rewrite every path of the report to its project-relative form.
void relativizeReport(report::Report& report, const std::string& root) {
  std::unordered_map<std::string, std::string> cache;
  auto relative = [&](std::string& file) {
    if (file.empty())
      return;
    auto [it, inserted] = cache.emplace(file, std::string());
    if (inserted)
      it->second = core::projectRelative(file, root);
    file = it->second;
  };
  for (analysis::AnalysisResult& result : report.results) {
    relative(result.file);
    for (analysis::Defect& defect : result.defects) {
      relative(defect.location.file);
      for (std::string& tu : defect.occurrenceTus)
        relative(tu);
      for (analysis::DefectEvent& event : defect.events)
        relative(event.loc.file);
    }
  }
  for (core::TuRecord& tu : report.incompleteTus) {
    relative(tu.file);
    for (core::TuDiagnostic& diagnostic : tu.diagnostics)
      relative(diagnostic.file);
  }
  report::canonicalizeReport(report);
}

/// T-81: drop defects located in headers (files that are not scanned TUs)
/// whose project-relative path does not match.
void filterHeaders(report::Report& report, const std::regex& filter,
                   const std::vector<std::string>& tus, const std::string& root) {
  std::set<std::string> units;
  for (const std::string& tu : tus)
    units.insert(core::pathKey(tu));
  std::unordered_map<std::string, bool> drop;
  for (analysis::AnalysisResult& result : report.results) {
    auto dropped = [&](const analysis::Defect& defect) {
      const std::string& file = defect.location.file;
      auto [it, inserted] = drop.emplace(file, false);
      if (inserted)
        it->second = !units.count(core::pathKey(file)) &&
                     !std::regex_search(core::projectRelative(file, root), filter);
      return it->second;
    };
    auto end = std::remove_if(result.defects.begin(), result.defects.end(), dropped);
    const auto n = static_cast<size_t>(result.defects.end() - end);
    result.defects.erase(end, result.defects.end());
    report.defectsReported -= n;
    report.defectsFiltered += n;
  }
}

/// Bind each explicit hunk to one analyzed file: a relative path is looked up
/// under the project root first, then under the current directory. Returns the
/// first spelling that names no analyzed TU or header.
std::string resolveHunkFiles(std::vector<DiffHunk>& hunks, const std::string& root,
                             const std::vector<std::string>& analyzed) {
  std::set<std::string> known;
  for (const std::string& file : analyzed)
    known.insert(core::pathKey(file));
  for (DiffHunk& hunk : hunks) {
    if (known.count(core::pathKey(hunk.file, root)))
      hunk.file = core::absolutePath(hunk.file, root);
    else if (known.count(core::pathKey(hunk.file)))
      hunk.file = core::absolutePath(hunk.file);
    else
      return hunk.file;
  }
  return {};
}

/// T-82: the units of a captured snapshot as frontend inputs.
std::vector<backend::UnitInput> unitInputs(const CapturedSnapshot& captured,
                                           const std::string& root, std::string& notes) {
  std::map<std::string, int> configurations;
  for (const backend::CompilationUnitRecord& unit : captured.units)
    ++configurations[unit.sourcePath];
  std::set<std::string> ignored;
  size_t changed = 0;
  std::vector<backend::UnitInput> inputs;
  for (size_t i = 0; i < captured.units.size(); ++i) {
    const backend::CompilationUnitRecord& unit = captured.units[i];
    capture::FrontendCommand command = capture::toFrontend(unit.arguments, unit.directory);
    ignored.insert(command.ignored.begin(), command.ignored.end());
    backend::UnitInput input;
    input.path = core::absolutePath(unit.sourcePath, root);
    input.args = std::move(command.args);
    if (configurations[unit.sourcePath] > 1)
      input.configuration = unit.output.empty() ? unit.id : unit.output;
    input.id = i;
    if (fileHash(input.path) != unit.contentHash)
      ++changed;
    inputs.push_back(std::move(input));
  }
  if (!ignored.empty()) {
    notes += "ignored compiler options:";
    for (const std::string& option : ignored)
      notes += " " + option;
    notes += "\n";
  }
  if (changed)
    notes += std::to_string(changed) + " source(s) changed since the capture\n";
  return inputs;
}

} // namespace

GateResult evaluateGate(const kagami::report::Report& report, const GateOptions& options) {
  GateResult out;
  if (options.maxDefects < -1 || options.maxHighDefects < -1 || options.maxIntegrity3Defects < -1) {
    out.exitCode = 3;
    out.error = "gate limits must be -1 or >=0";
    return out;
  }
  if (!report.error.empty()) {
    out.exitCode = 2;
    out.error = report.error;
    return out;
  }
  if (options.maxDefects < 0 && options.maxHighDefects < 0 && options.maxIntegrity3Defects < 0)
    return out; // gate unset: preserve the T-59 no-gate behavior

  const bool incomplete = !report.incompleteTus.empty();
  out.reportedDefects = report.defectsReported;
  for (const analysis::AnalysisResult& result : report.results) {
    for (const analysis::Defect& defect : result.defects) {
      if (defect.impact == analysis::Impact::High)
        ++out.highDefects;
      if (defect.integrity >= 3)
        ++out.integrity3Defects;
    }
  }

  bool failed = false;
  std::string violations;
  if (options.maxDefects >= 0 && out.reportedDefects > static_cast<size_t>(options.maxDefects)) {
    failed = true;
    violations += "defects: " + std::to_string(out.reportedDefects) + " > limit " +
                  std::to_string(options.maxDefects) + "\n";
  }
  if (options.maxHighDefects >= 0 &&
      out.highDefects > static_cast<size_t>(options.maxHighDefects)) {
    failed = true;
    violations += "high: " + std::to_string(out.highDefects) + " > limit " +
                  std::to_string(options.maxHighDefects) + "\n";
  }
  if (options.maxIntegrity3Defects >= 0 &&
      out.integrity3Defects > static_cast<size_t>(options.maxIntegrity3Defects)) {
    failed = true;
    violations += "integrity3: " + std::to_string(out.integrity3Defects) + " > limit " +
                  std::to_string(options.maxIntegrity3Defects) + "\n";
  }
  const std::string tus = std::to_string(report.incompleteTus.size());
  if (incomplete && !options.allowPartial) {
    out.exitCode = 2;
    out.output = "gate inconclusive: " + tus + " TU(s) not complete\n" + violations;
    return out;
  }
  if (failed) {
    out.exitCode = 1;
    out.output = "gate failed:\n" + violations;
    return out;
  }

  out.output = incomplete ? "gate inconclusive (--allow-partial, " + tus +
                                " TU(s) not complete), within limits: "
                          : std::string("gate passed: ");
  out.output += "defects=" + std::to_string(out.reportedDefects) +
                " high=" + std::to_string(out.highDefects) +
                " integrity3=" + std::to_string(out.integrity3Defects) + "\n";
  return out;
}

CiResult ciRecipe(const std::string& name) {
  CiResult out;
  if (name == "github") {
    out.output =
        "GitHub Actions (v0)\n"
        "steps:\n"
        "  - run: kagami analyze <DIR> --out <REPORT> --format sarif --gate-max-defects 0\n"
        "  - uses: github/codeql-action/upload-sarif@v3\n"
        "    with:\n"
        "      sarif_file: <REPORT>\n"
        "exit codes: 0=pass, 1=gate failure, 2=analysis error, 3=usage error\n";
    return out;
  }
  if (name == "jenkins") {
    out.output = "Jenkins pipeline (v0)\n"
                 "stage('KAGAMI') {\n"
                 "  sh 'kagami analyze <DIR> --out <REPORT> --format sarif --gate-max-defects 0'\n"
                 "}\n"
                 "exit codes: 0=pass, 1=gate failure, 2=analysis error, 3=usage error\n";
    return out;
  }
  if (name == "azure") {
    out.output =
        "Azure DevOps (v0)\n"
        "steps:\n"
        "- script: kagami analyze <DIR> --out <REPORT> --format sarif --gate-max-defects 0\n"
        "  displayName: KAGAMI quality gate\n"
        "exit codes: 0=pass, 1=gate failure, 2=analysis error, 3=usage error\n";
    return out;
  }
  if (name == "gitlab") {
    out.output = "GitLab CI (v0)\n"
                 "kagami:\n"
                 "  script:\n"
                 "    - kagami analyze <DIR> --out <REPORT> --format sarif --gate-max-defects 0\n"
                 "  artifacts:\n"
                 "    paths: [<REPORT>]\n"
                 "exit codes: 0=pass, 1=gate failure, 2=analysis error, 3=usage error\n";
    return out;
  }
  out.exitCode = 3;
  out.error = "unknown CI recipe: " + name;
  return out;
}

namespace {

bool validDiffLocation(const analysis::SourceLocation& loc) {
  return loc.line > 0 && !loc.file.empty();
}

/// Path comparison keys, cached per filter run: the same few files are looked
/// up for every event.
std::unordered_map<std::string, std::string>& fileKeys() {
  thread_local std::unordered_map<std::string, std::string> cache;
  return cache;
}

const std::string& fileKey(const std::string& file) {
  auto [it, inserted] = fileKeys().emplace(file, std::string());
  if (inserted)
    it->second = core::pathKey(file);
  return it->second;
}

bool sameFile(const std::string& a, const std::string& b) {
  return !a.empty() && !b.empty() && fileKey(a) == fileKey(b);
}

bool lineHunkMatches(const kagami::cli::DiffHunk& hunk, const analysis::SourceLocation& loc) {
  if (!validDiffLocation(loc) || !sameFile(loc.file, hunk.file))
    return false;
  return hunk.startLine <= loc.line && loc.line <= hunk.endLine;
}

bool lineDefectMatches(const analysis::Defect& defect,
                       const kagami::cli::DiffAwareOptions& options) {
  for (const auto& hunk : options.hunks) {
    if (!defect.events.empty()) {
      for (const auto& event : defect.events) {
        if (lineHunkMatches(hunk, event.loc))
          return true;
      }
    } else if (lineHunkMatches(hunk, defect.location)) {
      return true; // v0 fallback for flat Store/no-event Report subsets
    }
  }
  return false;
}

bool functionResultMatches(const analysis::AnalysisResult& result,
                           const kagami::cli::DiffAwareOptions& options) {
  if (result.function.empty())
    return false;
  for (const auto& hunk : options.hunks) {
    if (hunk.function == result.function && sameFile(hunk.file, result.file))
      return true;
  }
  return false;
}

bool functionDefectMatches(const analysis::AnalysisResult& result, const analysis::Defect& defect,
                           const kagami::cli::DiffAwareOptions& options) {
  for (const auto& hunk : options.hunks) {
    if (!sameFile(hunk.file, result.file) && !sameFile(hunk.file, defect.location.file))
      continue;
    if (!defect.function.empty() && defect.function == hunk.function)
      return true;
  }
  return false;
}

bool diffActive(const kagami::cli::DiffAwareOptions& options) {
  return !options.ref.empty() || !options.hunks.empty() || options.functionScope ||
         options.resolved;
}

} // namespace

DiffAwareResult validateDiffAware(const DiffAwareOptions& options) {
  DiffAwareResult out;
  if (!diffActive(options))
    return out;
  if (options.hunks.empty() && !options.resolved) {
    out.exitCode = 3;
    out.error = options.functionScope ? "diff-aware function hunks required in v0"
                                      : "diff-aware hunks required in v0";
    return out;
  }
  for (const auto& hunk : options.hunks) {
    if (hunk.file.empty()) {
      out.exitCode = 3;
      out.error = "diff hunk file required";
      return out;
    }
    if (options.functionScope) {
      if (hunk.function.empty()) {
        out.exitCode = 3;
        out.error = "diff-aware function hunk requires function";
        return out;
      }
    } else if (hunk.startLine <= 0 || hunk.endLine < hunk.startLine) {
      out.exitCode = 3;
      out.error = "invalid diff hunk range";
      return out;
    }
  }
  return out;
}

DiffAwareResult filterDiffAware(kagami::report::Report& report, const DiffAwareOptions& options) {
  auto validation = validateDiffAware(options);
  if (validation.exitCode != 0)
    return validation;

  DiffAwareResult out;
  if (!report.error.empty()) {
    out.exitCode = 2;
    out.error = report.error;
    return out;
  }
  if (!diffActive(options))
    return out; // no diff-aware options: preserve the T-56 report unchanged

  fileKeys().clear();
  size_t remaining = 0;
  for (analysis::AnalysisResult& result : report.results) {
    const bool wholeFunction = options.functionScope && functionResultMatches(result, options);
    std::vector<analysis::Defect> kept;
    for (analysis::Defect& defect : result.defects) {
      bool keep = wholeFunction;
      if (!keep) {
        if (options.functionScope)
          keep = functionDefectMatches(result, defect, options);
        else
          keep = lineDefectMatches(defect, options);
      }
      if (keep)
        kept.push_back(std::move(defect));
      else
        ++out.defectsFiltered;
    }
    result.defects = std::move(kept);
    remaining += result.defects.size();
  }
  report.defectsReported = remaining;
  kagami::report::canonicalizeReport(report);
  out.output = "diff-aware: reported=" + std::to_string(remaining) +
               " filtered=" + std::to_string(out.defectsFiltered) + "\n";
  return out;
}

bool registerDefaultCheckers(analysis::CheckerRegistry& registry) {
  return addDefaultCheckers<
             kagami::checkers::BackwardBufferOverflowChecker,
             kagami::checkers::CompareBeforeAssignChecker, kagami::checkers::DeadErrorCheckChecker,
             kagami::checkers::DeadCodeChecker, kagami::checkers::DerefAfterNullChecker,
             kagami::checkers::DivByZeroChecker, kagami::checkers::DoubleFreeChecker,
             kagami::checkers::ForwardBufferOverflowChecker, kagami::checkers::IntOverflowChecker,
             kagami::checkers::LeakChecker, kagami::checkers::NullArithChecker,
             kagami::checkers::NullAssignThenCheckChecker, kagami::checkers::NullForwardChecker,
             kagami::checkers::NullReturnsChecker, kagami::checkers::OffByOneChecker,
             kagami::checkers::ResourceLeakChecker, kagami::checkers::SelfAssignmentChecker,
             kagami::checkers::ShiftProblemChecker, kagami::checkers::TruncatedConversionChecker,
             kagami::checkers::UninitMemberChecker, kagami::checkers::UninitPtrChecker,
             kagami::checkers::UninitScalarChecker, kagami::checkers::UseAfterFreeChecker,
             kagami::checkers::UnusedVariableChecker, kagami::checkers::UnusedFunctionChecker,
             kagami::checkers::InvalidFreeChecker, kagami::checkers::DeleteMismatchChecker,
             kagami::checkers::ReallocMisuseChecker,
             // T-94: control flow and logic.
             kagami::checkers::TautologicalExprChecker, kagami::checkers::MissingBreakChecker,
             kagami::checkers::MissingDefaultChecker, kagami::checkers::InfiniteLoopChecker,
             kagami::checkers::MisleadingBlockChecker, kagami::checkers::OperatorMisuseChecker,
             kagami::checkers::UnboundedRecursionChecker, kagami::checkers::ReachableAssertChecker,
             kagami::checkers::RedundantAssignmentChecker, kagami::checkers::LockUsageChecker,
             // T-91: taint.
             kagami::checkers::FormatStringChecker, kagami::checkers::CommandInjectionChecker,
             kagami::checkers::PathTraversalChecker, kagami::checkers::SqlInjectionChecker,
             kagami::checkers::LdapInjectionChecker, kagami::checkers::LibraryPathChecker,
             kagami::checkers::ConfigControlChecker, kagami::checkers::UntrustedCopyChecker,
             kagami::checkers::AllocationSizeChecker, kagami::checkers::UnboundedWorkChecker,
             kagami::checkers::SignExtensionChecker,
             // T-90: buffer sizes and string lengths.
             kagami::checkers::BufferSizeMismatchChecker,
             kagami::checkers::MissingNulTerminationChecker, kagami::checkers::StrFuncMisuseChecker,
             kagami::checkers::AllocSizeMismatchChecker>(registry) &&
         kagami::checkers::addApiCheckers(registry);
}

AnalyzeResult analyzeDir(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry) {
  AnalyzeResult out;
  const bool isCaptured = !options.captured.empty();
  if (options.dir.empty() && !isCaptured) {
    out.exitCode = 3;
    out.error = "scan directory required";
    return out;
  }
  if (options.out.empty() && options.db.empty()) {
    out.exitCode = 3;
    out.error = "output path required";
    return out;
  }
  if (options.format != "json" && options.format != "html" && options.format != "sarif") {
    out.exitCode = 3;
    out.error = "unknown report format: " + options.format;
    return out;
  }
  if (options.minIntegrity < 1 || options.minIntegrity > 4) {
    out.exitCode = 3;
    out.error = "min-integrity must be in 1..4";
    return out;
  }
  if (options.gate.maxDefects < -1 || options.gate.maxHighDefects < -1 ||
      options.gate.maxIntegrity3Defects < -1) {
    out.exitCode = 3;
    out.error = "gate limits must be -1 or >=0";
    return out;
  }
  std::regex headerFilter;
  try {
    headerFilter.assign(options.headerFilter);
  } catch (const std::regex_error& e) {
    out.exitCode = 3;
    out.error = "invalid --header-filter regex: " + std::string(e.what());
    return out;
  }
  engine::UserModels models;
  for (const std::string& file : options.models) {
    std::ifstream in(core::toFsPath(file), std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    const std::string wrong =
        in ? engine::parseModels(text.str(), models) : std::string("cannot read the file");
    if (!wrong.empty()) {
      out.exitCode = 3;
      out.error = "--models " + file + ": " + wrong;
      return out;
    }
  }
  DiffAwareOptions diffAware = options.diffAware;
  const bool fromGit =
      !diffAware.ref.empty() && diffAware.hunks.empty() && !diffAware.functionScope;
  diffAware.resolved = diffAware.resolved || fromGit;
  auto diffValidation = validateDiffAware(diffAware);
  if (diffValidation.exitCode != 0) {
    out.exitCode = diffValidation.exitCode;
    out.error = diffValidation.error;
    return out;
  }

  CapturedSnapshot captured;
  std::error_code ec;
  if (isCaptured) {
    out.exitCode = loadCaptured(options.capturedDb, options.captured, captured, out.error);
    if (out.exitCode != 0)
      return out;
  } else if (!std::filesystem::is_directory(core::toFsPath(options.dir), ec) || ec) {
    out.exitCode = 3;
    out.error = "scan directory is not a directory: " + options.dir;
    return out;
  }
  // A captured snapshot is filled once; --snapshot analyzes it into a new one.
  const bool inPlace = isCaptured && !options.db.empty() && options.snapshotId.empty();
  if (inPlace && captured.analyzed) {
    out.exitCode = 3;
    out.error = "snapshot is already analyzed: " + captured.snapshot.id +
                " (capture again, or pass --snapshot <new id> or --no-store)";
    return out;
  }

  if (!options.db.empty() && !inPlace) {
    out.exitCode = checkNewSnapshotId(options.db, options.snapshotId, out.error);
    if (out.exitCode != 0)
      return out;
  }

  const std::string root = core::absolutePath(isCaptured ? captured.snapshot.project : options.dir);
  if (fromGit) {
    GitDiffResult git = gitDiffHunks(root, diffAware.ref);
    if (!git.error.empty()) {
      out.exitCode = 3;
      out.error = git.error;
      return out;
    }
    diffAware.hunks = std::move(git.hunks);
  }

  backend::ParallelOptions parallel;
  parallel.dir = root;
  parallel.extensions = options.extensions;
  parallel.clangArgs = options.clangArgs;
  parallel.jobs = options.jobs;
  analysis::DriverOptions driver;
  driver.styleOnly = options.styleOnly;
  driver.systemHeaders = options.systemHeaders;
  driver.models = &models;
  std::ofstream engineLog;
  if (!options.engineLog.empty()) {
    engineLog.open(options.engineLog, std::ios::binary);
    if (!engineLog) {
      out.exitCode = 3;
      out.error = "--engine-log " + options.engineLog + ": cannot write the file";
      return out;
    }
    driver.observer = checkers::engineLog(engineLog);
  }
  backend::ParallelResult analyzed;
  if (isCaptured) {
    driver.projectRoot = root;
    analyzed = backend::parallelAnalyzeUnits(unitInputs(captured, root, out.notes), parallel,
                                             registry, driver);
  } else {
    analyzed = backend::parallelAnalyzeDir(parallel, registry, driver);
  }
  out.functionsAnalyzed = analyzed.functionsAnalyzed;
  out.budgetExhausted = analyzed.budgetExhausted;
  out.truncatedFunctions = analyzed.truncatedFunctions;
  if (!analyzed.error.empty()) {
    out.exitCode = 2;
    out.error = analyzed.error;
    return out;
  }

  if (!fromGit) {
    // Files that carry a finding count as analyzed too (#line, generated code).
    for (const analysis::AnalysisResult& result : analyzed.results) {
      analyzed.files.push_back(result.file);
      for (const analysis::Defect& defect : result.defects)
        analyzed.files.push_back(defect.location.file);
    }
    const std::string unmatched = resolveHunkFiles(diffAware.hunks, root, analyzed.files);
    if (!unmatched.empty()) {
      out.exitCode = 3;
      out.error = "diff hunk file matches no analyzed TU or header: " + unmatched;
      return out;
    }
  }

  report::ReportOptions reportOptions;
  reportOptions.minIntegrity = options.minIntegrity;
  auto report = report::makeReport(analyzed.results, reportOptions);
  out.defectsReported = report.defectsReported;
  out.defectsFiltered = report.defectsFiltered;
  if (!report.error.empty()) {
    out.exitCode = 3;
    out.error = report.error;
    return out;
  }

  report.incompleteTus = analyzed.incompleteTus;
  if (!options.headerFilter.empty())
    filterHeaders(report, headerFilter, analyzed.tus, root);
  auto diff = filterDiffAware(report, diffAware);
  out.defectsDiffFiltered = diff.defectsFiltered;
  out.diffOutput = diff.output;
  if (diff.exitCode != 0) {
    out.exitCode = diff.exitCode;
    out.error = diff.error;
    return out;
  }
  out.defectsReported = report.defectsReported;
  out.defectsFiltered = report.defectsFiltered;

  relativizeReport(report, root);
  out.incompleteTus = report.incompleteTus;
  out.tuOutput = tuSummary(report.incompleteTus);

  if (!options.db.empty()) {
    // The snapshot keeps the unfiltered result: min-integrity, the
    // header filter and diff-aware only shape the report and the gate.
    auto full = report::makeReport(analyzed.results);
    full.incompleteTus = analyzed.incompleteTus;
    relativizeReport(full, root);
    std::string storeError;
    out.snapshotId = storeAnalysis(options, root, registry, analyzed, full,
                                   isCaptured ? &captured : nullptr, report, storeError);
    if (out.snapshotId.empty()) {
      out.exitCode = 2;
      out.error = "cannot save snapshot: " + storeError;
      return out;
    }
  }

  std::string saveError;
  bool saved = options.out.empty(); // stored only
  if (saved) {
  } else if (options.format == "json") {
    saved = report::saveReport(options.out, report, saveError);
  } else if (options.format == "html") {
    report::HtmlOptions htmlOptions;
    saved = report::saveHtml(options.out, report, htmlOptions, saveError);
  } else {
    report::SarifOptions sarifOptions;
    saved = report::saveSarif(options.out, report, sarifOptions, saveError);
  }
  if (!saved) {
    out.exitCode = 2;
    out.error = saveError;
    return out;
  }

  out.reportPath = options.out;
  out.completed = true;
  auto gate = evaluateGate(report, options.gate);
  out.gateReportedDefects = gate.reportedDefects;
  out.gateHighDefects = gate.highDefects;
  out.gateIntegrity3Defects = gate.integrity3Defects;
  out.gateOutput = gate.output;
  out.exitCode = gate.exitCode;
  out.error = gate.error;
  if (!report.incompleteTus.empty() && !options.gate.allowPartial && out.exitCode < 2) {
    out.exitCode = 2; // no gate configured: an incomplete TU is still a failure
    out.error = "analysis incomplete (see --allow-partial)";
  } else if (out.exitCode == 2 && out.error.empty()) {
    out.error = "analysis incomplete (see --allow-partial)";
  }
  return out;
}

} // namespace kagami::cli
