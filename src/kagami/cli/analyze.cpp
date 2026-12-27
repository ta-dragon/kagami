// src/kagami/cli/analyze.cpp — kagami analyze CLI (T-59/T-62/T-63/T-67/T-68).

#include "cli/analyze.h"

#include "backend/parallel.h"
#include "report/html.h"
#include "report/json.h"
#include "report/sarif.h"

#include "checkers/backward_buffer_overflow.h"
#include "checkers/compare_before_assign.h"
#include "checkers/dead_code.h"
#include "checkers/dead_error_check.h"
#include "checkers/deref_after_null.h"
#include "checkers/div_by_zero.h"
#include "checkers/double_free.h"
#include "checkers/forward_buffer_overflow.h"
#include "checkers/int_overflow.h"
#include "checkers/leak.h"
#include "checkers/null_arith.h"
#include "checkers/null_assign_then_check.h"
#include "checkers/null_forward.h"
#include "checkers/null_returns.h"
#include "checkers/off_by_one.h"
#include "checkers/resource_leak.h"
#include "checkers/self_assignment.h"
#include "checkers/shift_problem.h"
#include "checkers/truncated_conversion.h"
#include "checkers/uninit_member.h"
#include "checkers/uninit_ptr.h"
#include "checkers/uninit_scalar.h"
#include "checkers/unused_function.h"
#include "checkers/unused_variable.h"
#include "checkers/use_after_free.h"

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <system_error>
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

std::string errorList(const std::vector<backend::ParallelError>& errors) {
  std::string out = "TU analysis errors:";
  for (const backend::ParallelError& error : errors)
    out += "\n" + error.path + ": " + error.message;
  return out;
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
  if (failed) {
    out.exitCode = 1;
    out.output = "gate failed:\n" + violations;
    return out;
  }

  out.output = "gate passed: defects=" + std::to_string(out.reportedDefects) +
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

bool lineHunkMatches(const kagami::cli::DiffHunk& hunk, const analysis::SourceLocation& loc) {
  if (!validDiffLocation(loc) || loc.file != hunk.file)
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
    if (hunk.file == result.file && hunk.function == result.function)
      return true;
  }
  return false;
}

bool functionDefectMatches(const analysis::AnalysisResult& result, const analysis::Defect& defect,
                           const kagami::cli::DiffAwareOptions& options) {
  for (const auto& hunk : options.hunks) {
    if (hunk.file != result.file && hunk.file != defect.location.file)
      continue;
    if (!defect.function.empty() && defect.function == hunk.function)
      return true;
  }
  return false;
}

bool diffActive(const kagami::cli::DiffAwareOptions& options) {
  return !options.ref.empty() || !options.hunks.empty() || options.functionScope;
}

} // namespace

DiffAwareResult validateDiffAware(const DiffAwareOptions& options) {
  DiffAwareResult out;
  if (!diffActive(options))
    return out;
  if (options.hunks.empty()) {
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
      kagami::checkers::BackwardBufferOverflowChecker, kagami::checkers::CompareBeforeAssignChecker,
      kagami::checkers::DeadErrorCheckChecker, kagami::checkers::DeadCodeChecker,
      kagami::checkers::DerefAfterNullChecker, kagami::checkers::DivByZeroChecker,
      kagami::checkers::DoubleFreeChecker, kagami::checkers::ForwardBufferOverflowChecker,
      kagami::checkers::IntOverflowChecker, kagami::checkers::LeakChecker,
      kagami::checkers::NullArithChecker, kagami::checkers::NullAssignThenCheckChecker,
      kagami::checkers::NullForwardChecker, kagami::checkers::NullReturnsChecker,
      kagami::checkers::OffByOneChecker, kagami::checkers::ResourceLeakChecker,
      kagami::checkers::SelfAssignmentChecker, kagami::checkers::ShiftProblemChecker,
      kagami::checkers::TruncatedConversionChecker, kagami::checkers::UninitMemberChecker,
      kagami::checkers::UninitPtrChecker, kagami::checkers::UninitScalarChecker,
      kagami::checkers::UseAfterFreeChecker, kagami::checkers::UnusedVariableChecker,
      kagami::checkers::UnusedFunctionChecker>(registry);
}

AnalyzeResult analyzeDir(const AnalyzeOptions& options, const analysis::CheckerRegistry& registry) {
  AnalyzeResult out;
  if (options.dir.empty()) {
    out.exitCode = 3;
    out.error = "scan directory required";
    return out;
  }
  if (options.out.empty()) {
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
  auto diffValidation = validateDiffAware(options.diffAware);
  if (diffValidation.exitCode != 0) {
    out.exitCode = diffValidation.exitCode;
    out.error = diffValidation.error;
    return out;
  }

  std::error_code ec;
  if (!std::filesystem::is_directory(std::filesystem::path(options.dir), ec) || ec) {
    out.exitCode = 3;
    out.error = "scan directory is not a directory: " + options.dir;
    return out;
  }

  backend::ParallelOptions parallel;
  parallel.dir = options.dir;
  parallel.extensions = options.extensions;
  parallel.clangArgs = options.clangArgs;
  parallel.jobs = options.jobs;
  analysis::DriverOptions driver;
  driver.styleOnly = options.styleOnly;
  auto analyzed = backend::parallelAnalyzeDir(parallel, registry, driver);
  out.functionsAnalyzed = analyzed.functionsAnalyzed;
  out.budgetExhausted = analyzed.budgetExhausted;
  if (!analyzed.error.empty()) {
    out.exitCode = 2;
    out.error = analyzed.error;
    return out;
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

  auto diff = filterDiffAware(report, options.diffAware);
  out.defectsDiffFiltered = diff.defectsFiltered;
  out.diffOutput = diff.output;
  if (diff.exitCode != 0) {
    out.exitCode = diff.exitCode;
    out.error = diff.error;
    return out;
  }
  out.defectsReported = report.defectsReported;
  out.defectsFiltered = report.defectsFiltered;

  std::string saveError;
  bool saved = false;
  if (options.format == "json") {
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
  if (!analyzed.errors.empty()) {
    out.exitCode = 2;
    out.error = errorList(analyzed.errors);
    return out;
  }

  auto gate = evaluateGate(report, options.gate);
  out.gateReportedDefects = gate.reportedDefects;
  out.gateHighDefects = gate.highDefects;
  out.gateIntegrity3Defects = gate.integrity3Defects;
  out.gateOutput = gate.output;
  if (gate.exitCode == 3) {
    out.exitCode = 3;
    out.error = gate.error;
    return out;
  }
  if (gate.exitCode == 2) {
    out.exitCode = 2;
    out.error = gate.error;
    return out;
  }
  out.exitCode = gate.exitCode;
  return out;
}

} // namespace kagami::cli
