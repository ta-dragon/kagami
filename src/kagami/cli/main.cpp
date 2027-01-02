// KAGAMI — CLI (Phase 0 spike).
//
//   kagami version
//   kagami analyze <DIR> --out <PATH> [--format json|html|sarif]
//   kagami ci <github|jenkins|azure|gitlab>
//   kagami parse <file> [clang args...] [options]

#include "analysis/corpus.h"
#include "backend/incremental.h"
#include "capture/build.h"
#include "cli/analyze.h"
#include "cli/capture_command.h"
#include "cli/database.h"
#include "cli/report.h"
#include "cli/triage.h"
#include "core/deep_stack.h"
#include "core/path.h"
#include "core/version.h"
#include "dashboard/serve.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"

#include <sqlite3.h>
#ifdef KAGAMI_HAVE_CLANG
#include <clang-c/Index.h>
#endif

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <cstdio>
#include <dbghelp.h> // dbghelp.h requires windows.h first; blank line keeps the sort.

namespace {
LONG WINAPI crashFilter(EXCEPTION_POINTERS* ep) {
  void* stack[64];
  USHORT n = CaptureStackBackTrace(0, 64, stack, nullptr);
  std::fprintf(stderr, "=== KAGAMI crash: code 0x%08lX at %p ===\n",
               static_cast<unsigned long>(ep->ExceptionRecord->ExceptionCode),
               ep->ExceptionRecord->ExceptionAddress);
  HANDLE proc = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
  SymInitialize(proc, nullptr, TRUE);
  for (USHORT i = 0; i < n; ++i) {
    char* si = static_cast<char*>(std::calloc(sizeof(SYMBOL_INFO) + 1024, 1));
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(si);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 1024;
    DWORD64 disp = 0;
    if (SymFromAddr(proc, reinterpret_cast<DWORD64>(stack[i]), &disp, sym)) {
      IMAGEHLP_LINE64 line64{};
      line64.SizeOfStruct = sizeof(IMAGEHLP_LINE64);
      DWORD lineDisp = 0;
      const char* file = "?";
      unsigned long lineNo = 0;
      if (SymGetLineFromAddr64(proc, reinterpret_cast<DWORD64>(stack[i]), &lineDisp, &line64)) {
        file = line64.FileName;
        lineNo = line64.LineNumber;
      }
      std::fprintf(stderr, "#%02d %s  (%s:%lu)\n", i, sym->Name, file, lineNo);
    } else {
      std::fprintf(stderr, "#%02d ?  %p\n", i, stack[i]);
    }
    std::free(si);
  }
  return EXCEPTION_EXECUTE_HANDLER;
}
} // namespace
#endif

using namespace kagami; // ir:: / frontend:: / midend::

namespace {

void printUsage() {
  std::cout << "KAGAMI " KAGAMI_VERSION_STRING " — C/C++ static analysis (Phase 0 spike)\n"
               "\n"
               "Usage:\n"
               "  kagami version\n"
               "  kagami analyze <DIR> [--out <PATH>] [--format json|html|sarif]\n"
               "  kagami analyze <snapshot-id|latest-captured> [...]\n"
               "  kagami capture --compile-db <PATH> [--snapshot <ID>]\n"
               "  kagami build [--snapshot <ID>] -- <build command...>\n"
               "  kagami corpus <DIR> [--jobs N]\n"
               "  kagami incremental <DIR> --snapshot <ID>\n"
               "  kagami report [snapshot-id] [--out <PATH>]\n"
               "  kagami snapshot list|show|delete|export ...\n"
               "  kagami diff <BASE...TARGET> [--format table|json]\n"
               "  kagami triage list|set|log ...\n"
               "  kagami rules list|show|set ...\n"
               "  kagami config show|validate <PATH>\n"
               "  kagami ci <github|jenkins|azure|gitlab>\n"
               "  kagami serve [snapshot-id] [--port <N>] [--once]\n"
               "  kagami parse <file> [options] [clang args...]\n"
               "\n"
               "Database (all commands): --db <PATH>, else <--project>/.kagami/kagami.db\n"
               "\n"
               "Options:\n"
               "  --ir          text IR dump (default)\n"
               "  --json        JSON IR dump\n"
               "  --cfg         dump CFG for every function\n"
               "  --diag        list diagnostics\n"
               "  --bench [n]   parse n times (default 5), report avg ms\n"
               "  --help, -h    this message\n"
               "\n"
               "Clang args (after options) are forwarded to the frontend, e.g.:\n"
               "  kagami parse src/foo.c -Iinclude -DDEBUG --std=c11\n";
}

void printAnalyzeUsage() {
  std::cout << "Usage:\n"
               "  kagami analyze <DIR> [options]\n"
               "  kagami analyze <snapshot-id|latest-captured> [options]\n"
               "\n"
               "An argument naming an existing directory is scanned; anything else is the\n"
               "id of a captured snapshot (--captured <ID> always is).\n"
               "\n"
               "Options:\n"
               "  --dir <DIR>          scan root (or pass DIR positionally)\n"
               "  --out <PATH>         exact JSON/HTML/SARIF report path\n"
               "                       (required with --no-store)\n"
               "  --db <PATH>          database (default: <project>/.kagami/kagami.db)\n"
               "  --project <DIR>      project root (default: the scan root)\n"
               "  --snapshot <ID>      snapshot id (default: snap-<UTC time>-<hex>)\n"
               "  --no-store           do not save a snapshot\n"
               "  --format <FORMAT>    json (default), html, or sarif\n"
               "  --min-integrity <1-4> report integrity filter\n"
               "  --jobs <N>           1=sequential, 0=auto, N=workers (default: 1)\n"
               "  --style-only         lint/style checkers only (no symbolic execution)\n"
               "  --diff-aware <REF>         changed lines only (git diff, or --diff-hunk)\n"
               "  --diff-aware-func          function-scope filter (v0 needs --diff-function)\n"
               "  --diff-hunk <FILE|START|END>  inclusive line hunk (repeatable, v0)\n"
               "  --diff-function <FILE|FUNCTION>  function hunk (repeatable, v0)\n"
               "  --gate-max-defects <N>     whole-report defect limit (-1 = unset)\n"
               "  --gate-max-high <N>        whole-report High defect limit (-1 = unset)\n"
               "  --gate-max-integrity3 <N>  integrity>=3 defect limit (-1 = unset)\n"
               "  --header-filter <REGEX>  report header defects only for matching paths\n"
               "  --system-headers     also analyze system headers\n"
               "  --allow-partial      exit 0/1 even if a TU did not parse completely\n"
               "  --extension <EXT>    additional TU extension (repeatable)\n"
               "  --clang-arg <ARG>    forwarded frontend argument (repeatable)\n"
               "  --models <FILE>      allocators, deallocators, noreturn functions of\n"
               "                       code that is not analyzed (docs/user/models.md)\n"
               "  --engine-log <FILE>  per function and line, what the path engine could\n"
               "                       not decide (JSON lines, for work on the analyzer)\n"
               "  --help, -h           this message\n";
}

void printIncrementalUsage() {
  std::cout << "Usage:\n"
               "  kagami incremental <DIR> --snapshot <ID>\n"
               "\n"
               "Options:\n"
               "  --dir <DIR>          scan root (or pass DIR positionally)\n"
               "  --db <PATH>          database (default: <project>/.kagami/kagami.db)\n"
               "  --snapshot <ID>      incremental snapshot id\n"
               "  --extension <EXT>    additional TU extension (repeatable)\n"
               "  --help, -h           this message\n";
}

void printCorpusUsage() {
  std::cout << "Usage:\n"
               "  kagami corpus <DIR> [--jobs N]\n"
               "\n"
               "Labels: <source>.expected, one '<checker-id> <line>' per line.\n"
               "Output: deterministic expected/detected/missed/FP rate summary.\n";
}

void printServeUsage() {
  std::cout << "Usage:\n"
               "  kagami serve [snapshot-id] [--port <N>] [--open] [--once]\n"
               "\n"
               "Options:\n"
               "  --port <N>           listen port (default: 8710; 0 = ephemeral test port)\n"
               "  --open               open the local dashboard in a browser\n"
               "  --once               handle one internal request and exit (test hook)\n"
               "  --method <GET|PATCH>  once-mode HTTP method (default: GET)\n"
               "  --request-body <JSON> once-mode PATCH JSON body\n"
               "  --request-path <PATH>  once-mode request target (default: /)\n"
               "  --db <PATH>          database (default: <project>/.kagami/kagami.db)\n"
               "  --project <DIR>      project root\n"
               "  --help, -h           this message\n";
}

void countDecls(const ir::Node* n, int& functions, int& records, int& enums, int& typedefs,
                int& vars, int& namespaces) {
  if (!n)
    return;
  using K = ir::Node::Kind;
  switch (n->kind) {
  case K::Function:
    ++functions;
    break;
  case K::Record:
    ++records;
    break;
  case K::Enum:
    ++enums;
    break;
  case K::Typedef:
    ++typedefs;
    break;
  case K::Var:
    ++vars;
    break;
  case K::Namespace:
    ++namespaces;
    break;
  default:
    break;
  }
  for (const ir::Node* k : n->kids)
    countDecls(k, functions, records, enums, typedefs, vars, namespaces);
}

const char* severityName(ir::Diagnostic::Severity s) {
  switch (s) {
  case ir::Diagnostic::Severity::Ignored:
    return "ignored";
  case ir::Diagnostic::Severity::Note:
    return "note";
  case ir::Diagnostic::Severity::Warning:
    return "warning";
  case ir::Diagnostic::Severity::Error:
    return "error";
  case ir::Diagnostic::Severity::Fatal:
    return "fatal";
  }
  return "?";
}

bool parseIntArg(const char* text, int& value) {
  if (!text || !*text)
    return false;
  char* end = nullptr;
  errno = 0;
  const long parsed = std::strtol(text, &end, 10);
  if (errno == ERANGE || end == text || !end || *end != '\0' ||
      parsed < (std::numeric_limits<int>::min)() || parsed > (std::numeric_limits<int>::max)())
    return false;
  value = static_cast<int>(parsed);
  return true;
}

bool parseJobsArg(const char* text, unsigned& value) {
  if (!text || !*text)
    return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long parsed = std::strtoul(text, &end, 10);
  if (errno == ERANGE || end == text || !end || *end != '\0' ||
      parsed > (std::numeric_limits<unsigned>::max)())
    return false;
  value = static_cast<unsigned>(parsed);
  return true;
}

bool parsePortArg(const char* text, unsigned& value) {
  if (!text || !*text)
    return false;
  errno = 0;
  char* end = nullptr;
  const unsigned long parsed = std::strtoul(text, &end, 10);
  if (errno == ERANGE || end == text || !end || *end != '\0' || parsed > 65535)
    return false;
  value = static_cast<unsigned>(parsed);
  return true;
}

bool parseDiffHunkArg(const std::string& text, cli::DiffHunk& hunk, bool function) {
  const auto separator = text.find('|');
  if (separator == std::string::npos || separator == 0)
    return false;
  if (function) {
    if (separator + 1 >= text.size())
      return false;
    hunk.file = text.substr(0, separator);
    hunk.function = text.substr(separator + 1);
    return !hunk.function.empty();
  }
  const auto endSeparator = text.find('|', separator + 1);
  if (endSeparator == std::string::npos)
    return false;
  hunk.file = text.substr(0, separator);
  const std::string start = text.substr(separator + 1, endSeparator - separator - 1);
  const std::string end = text.substr(endSeparator + 1);
  int startLine = 0;
  int endLine = 0;
  if (!parseIntArg(start.c_str(), startLine) || !parseIntArg(end.c_str(), endLine))
    return false;
  hunk.startLine = startLine;
  hunk.endLine = endLine;
  return true;
}

int cmdIncremental(int argc, char** argv) {
  backend::IncrementalOptions options;
  std::string dbPath;
  std::string project;
  auto nextValue = [&](int& i, const std::string& option, std::string& value) {
    if (i + 1 >= argc) {
      std::cerr << "kagami incremental: missing value for " << option << "\n";
      return false;
    }
    value = argv[++i];
    return true;
  };

  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printIncrementalUsage();
      return 0;
    }
    if (arg == "--dir" || arg == "--scan") {
      if (!nextValue(i, arg, options.dir))
        return 3;
    } else if (arg == "--db") {
      if (!nextValue(i, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextValue(i, arg, project))
        return 3;
    } else if (arg == "--snapshot") {
      if (!nextValue(i, arg, options.snapshotId))
        return 3;
    } else if (arg == "--extension") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      options.extensions.push_back(std::move(value));
    } else if (!arg.empty() && arg[0] != '-' && options.dir.empty()) {
      options.dir = arg;
    } else {
      std::cerr << "kagami incremental: unknown option/argument '" << arg << "'\n";
      return 3;
    }
  }
  if (options.dir.empty() || options.snapshotId.empty()) {
    std::cerr << "kagami incremental: scan directory and snapshot required\n";
    return 3;
  }

  backend::Store store;
  std::string openError;
  const std::string path = cli::defaultDbPath(dbPath, project, options.dir);
  if (const int code = cli::openDatabase(store, path, true, openError)) {
    std::cerr << "kagami incremental: " << openError << "\n";
    return code;
  }
  auto result = incrementalScan(store, options);
  store.close();
  if (!result.error.empty()) {
    std::cerr << "kagami incremental: " << result.error << "\n";
    return 2;
  }
  std::cout << "incremental: changed=" << result.changed.size()
            << " unchanged=" << result.unchanged.size() << "\n";
  return 0;
}

int cmdCorpus(int argc, char** argv) {
  backend::ParallelOptions options;
  options.jobs = 1; // deterministic test/default; --jobs 0/N selects workers
  auto nextValue = [&](int& i, const std::string& option, std::string& value) {
    if (i + 1 >= argc) {
      std::cerr << "kagami corpus: missing value for " << option << "\n";
      return false;
    }
    value = argv[++i];
    return true;
  };

  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printCorpusUsage();
      return 0;
    }
    if (arg == "--dir" || arg == "--scan") {
      if (!nextValue(i, arg, options.dir))
        return 3;
    } else if (arg == "--jobs") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      unsigned parsed = 0;
      if (!parseJobsArg(value.c_str(), parsed)) {
        std::cerr << "kagami corpus: invalid --jobs: " << value << "\n";
        return 3;
      }
      options.jobs = parsed;
    } else if (!arg.empty() && arg[0] != '-' && options.dir.empty()) {
      options.dir = arg;
    } else {
      std::cerr << "kagami corpus: unknown option/argument '" << arg << "'\n";
      return 3;
    }
  }
  if (options.dir.empty()) {
    std::cerr << "kagami corpus: scan directory required\n";
    return 3;
  }

  analysis::CheckerRegistry registry;
  if (!cli::registerDefaultCheckers(registry)) {
    std::cerr << "kagami corpus: cannot register default checkers\n";
    return 2;
  }
  analysis::DriverOptions driver;
  auto result = analysis::runCorpus(options, registry, driver);
  for (const backend::ParallelError& e : result.errors)
    std::cerr << "kagami corpus: " << e.path << ": " << e.message << "\n";
  if (!result.error.empty()) {
    std::cerr << "kagami corpus: " << result.error << "\n";
    return 2;
  }
  // Failed cases are counted in the report and also fail the command.
  std::cout << result.rate.summary() << "\n\n" << result.rate.table();
  return result.errors.empty() ? 0 : 2;
}

int cmdAnalyze(int argc, char** argv) {
  cli::AnalyzeOptions options;
  std::string dbPath;
  std::string project;
  bool noStore = false;
  bool explicitDir = false;
  auto nextValue = [&](int& i, const std::string& option, std::string& value) {
    if (i + 1 >= argc) {
      std::cerr << "kagami analyze: missing value for " << option << "\n";
      return false;
    }
    value = argv[++i];
    return true;
  };

  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printAnalyzeUsage();
      return 0;
    }
    if (arg == "--dir" || arg == "--scan") {
      if (!nextValue(i, arg, options.dir))
        return 3;
      explicitDir = true;
    } else if (arg == "--captured") {
      if (!nextValue(i, arg, options.captured))
        return 3;
    } else if (arg == "--out") {
      if (!nextValue(i, arg, options.out))
        return 3;
    } else if (arg == "--db") {
      if (!nextValue(i, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextValue(i, arg, project))
        return 3;
    } else if (arg == "--snapshot") {
      if (!nextValue(i, arg, options.snapshotId))
        return 3;
    } else if (arg == "--no-store") {
      noStore = true;
    } else if (arg == "--format") {
      if (!nextValue(i, arg, options.format))
        return 3;
    } else if (arg == "--min-integrity") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      int parsed = 0;
      if (!parseIntArg(value.c_str(), parsed)) {
        std::cerr << "kagami analyze: invalid --min-integrity: " << value << "\n";
        return 3;
      }
      options.minIntegrity = parsed;
    } else if (arg == "--jobs") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      unsigned parsed = 0;
      if (!parseJobsArg(value.c_str(), parsed)) {
        std::cerr << "kagami analyze: invalid --jobs: " << value << "\n";
        return 3;
      }
      options.jobs = parsed;
    } else if (arg == "--allow-partial") {
      options.gate.allowPartial = true;
    } else if (arg == "--header-filter") {
      if (!nextValue(i, arg, options.headerFilter))
        return 3;
    } else if (arg == "--system-headers") {
      options.systemHeaders = true;
    } else if (arg == "--style-only") {
      options.styleOnly = true;
    } else if (arg == "--diff-aware") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      options.diffAware.ref = std::move(value);
    } else if (arg == "--diff-aware-func") {
      options.diffAware.functionScope = true;
    } else if (arg == "--diff-hunk" || arg == "--diff-function") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      cli::DiffHunk hunk;
      const bool function = arg == "--diff-function";
      if (!parseDiffHunkArg(value, hunk, function)) {
        std::cerr << "kagami analyze: invalid diff hunk: " << value << "\n";
        return 3;
      }
      if (function)
        options.diffAware.functionScope = true;
      options.diffAware.hunks.push_back(std::move(hunk));
    } else if (arg == "--gate-max-defects" || arg == "--gate-max-high" ||
               arg == "--gate-max-integrity3") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      int parsed = 0;
      if (!parseIntArg(value.c_str(), parsed)) {
        std::cerr << "kagami analyze: invalid gate limit: " << value << "\n";
        return 3;
      }
      if (arg == "--gate-max-defects")
        options.gate.maxDefects = parsed;
      else if (arg == "--gate-max-high")
        options.gate.maxHighDefects = parsed;
      else
        options.gate.maxIntegrity3Defects = parsed;
    } else if (arg == "--extension") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      options.extensions.push_back(std::move(value));
    } else if (arg == "--clang-arg") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      options.clangArgs.push_back(std::move(value));
    } else if (arg == "--engine-log") {
      if (!nextValue(i, arg, options.engineLog))
        return 3;
    } else if (arg == "--models") {
      std::string value;
      if (!nextValue(i, arg, value))
        return 3;
      options.models.push_back(std::move(value));
    } else if (!arg.empty() && arg[0] != '-' && options.dir.empty()) {
      options.dir = arg;
    } else {
      std::cerr << "kagami analyze: unknown option/argument '" << arg << "'\n";
      return 3;
    }
  }

  analysis::CheckerRegistry registry;
  if (!cli::registerDefaultCheckers(registry)) {
    std::cerr << "kagami analyze: cannot register default checkers\n";
    return 3;
  }
  if (noStore && !options.snapshotId.empty()) {
    std::cerr << "kagami analyze: --snapshot and --no-store exclude each other\n";
    return 3;
  }
  std::error_code ec;
  if (!explicitDir && options.captured.empty() && !options.dir.empty() &&
      !std::filesystem::is_directory(core::toFsPath(options.dir), ec))
    options.captured = std::move(options.dir), options.dir.clear();
  if (!options.captured.empty() && !options.dir.empty()) {
    std::cerr << "kagami analyze: a directory and a captured snapshot exclude each other\n";
    return 3;
  }
  const std::string database = cli::defaultDbPath(dbPath, project, options.dir);
  const bool hasInput = !options.dir.empty() || !options.captured.empty();
  if (!noStore && hasInput)
    options.db = database;
  if (!options.captured.empty())
    options.capturedDb = database;
  std::string settingsError;
  if (hasInput && !cli::applyRuleSettings(database, registry, settingsError)) {
    std::cerr << "kagami analyze: " << settingsError << "\n";
    return 2;
  }
  auto result = cli::analyzeDir(options, registry);
  if (!result.error.empty())
    std::cerr << "kagami analyze: " << result.error << "\n";
  std::cout << result.notes << result.tuOutput;
  if (!result.snapshotId.empty())
    std::cout << "snapshot: " << result.snapshotId << "\n";
  if (result.completed) {
    std::cout << "analyze: " << result.functionsAnalyzed << " functions, " << result.defectsReported
              << " defects reported, " << result.defectsFiltered << " filtered\n";
    if (!result.reportPath.empty())
      std::cout << "report: " << result.reportPath << "\n";
    if (!result.truncatedFunctions.empty()) {
      std::cout << "analysis truncated (limits) in " << result.truncatedFunctions.size()
                << " functions:";
      for (const std::string& name : result.truncatedFunctions)
        std::cout << " " << name;
      std::cout << "\n";
    }
    if (!result.diffOutput.empty())
      std::cout << result.diffOutput;
    if (!result.gateOutput.empty())
      std::cout << result.gateOutput;
  }
  return result.exitCode;
}

int cmdCi(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami ci: github|jenkins|azure|gitlab required\n";
    return 3;
  }
  if (argc > 3) {
    std::cerr << "kagami ci: expected one recipe name\n";
    return 3;
  }
  const std::string name = argv[2];
  if (name == "--help" || name == "-h") {
    std::cout << "Usage: kagami ci <github|jenkins|azure|gitlab>\n";
    return 0;
  }
  auto result = cli::ciRecipe(name);
  if (!result.error.empty())
    std::cerr << "kagami ci: " << result.error << "\n";
  if (result.exitCode == 0)
    std::cout << result.output;
  return result.exitCode;
}

bool nextArg(int& i, int argc, char** argv, const std::string& option, std::string& value) {
  if (i + 1 >= argc) {
    std::cerr << "kagami: missing value for " << option << "\n";
    return false;
  }
  value = argv[++i];
  return true;
}

bool parseLimitArg(const char* text, size_t& value) {
  if (!text || !*text)
    return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long long parsed = std::strtoull(text, &end, 10);
  if (errno == ERANGE || end == text || !end || *end != '\0' ||
      parsed > (std::numeric_limits<size_t>::max)())
    return false;
  value = static_cast<size_t>(parsed);
  return true;
}

void printTriageUsage() {
  std::cout << "Usage:\n"
               "  kagami triage list [--state new|confirmed|fp|fixed|deferred]\n"
               "  kagami triage set <DEFECT-ID|fingerprint> --state <STATE>\n"
               "  kagami triage log <DEFECT-ID>\n"
               "\n"
               "Common v0 options:\n"
               "  --db <PATH>          database (default: <project>/.kagami/kagami.db)\n"
               "  --project <DIR>      project root\n"
               "  --help, -h           this message\n";
}

void printStoreUsage() {
  std::cout << "Usage:\n"
               "  kagami report [snapshot-id|latest] [--out <PATH>]\n"
               "  kagami snapshot list|show|delete|export ...\n"
               "  kagami diff <BASE...TARGET> [--format table|json]\n"
               "\n"
               "Common v0 options:\n"
               "  --db <PATH>          database (default: <project>/.kagami/kagami.db)\n"
               "  --project <DIR>      project root\n"
               "  --out <PATH>         exact output file; empty means stdout\n"
               "  --format <FORMAT>    report: html|json|sarif; diff: table|json\n"
               "  --help, -h           this message\n";
}

int cmdReport(int argc, char** argv) {
  cli::ReportCliOptions options;
  std::string dbPath;
  std::string project;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printStoreUsage();
      return 0;
    }
    if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (arg == "--format") {
      if (!nextArg(i, argc, argv, arg, options.format))
        return 3;
    } else if (arg == "--out") {
      if (!nextArg(i, argc, argv, arg, options.out))
        return 3;
    } else if (arg == "--min-integrity") {
      std::string value;
      if (!nextArg(i, argc, argv, arg, value))
        return 3;
      int parsed = 0;
      if (!parseIntArg(value.c_str(), parsed)) {
        std::cerr << "kagami report: invalid --min-integrity: " << value << "\n";
        return 3;
      }
      options.minIntegrity = parsed;
    } else if (!arg.empty() && arg[0] != '-' && options.snapshotId.empty()) {
      options.snapshotId = arg;
    } else {
      std::cerr << "kagami report: unknown option/argument '" << arg << "'\n";
      return 3;
    }
  }

  backend::Store store;
  std::string openError;
  if (const int code =
          cli::openDatabase(store, cli::defaultDbPath(dbPath, project), false, openError)) {
    std::cerr << "kagami report: " << openError << "\n";
    return code;
  }
  auto result = cli::report(store, options);
  store.close();
  if (!result.error.empty())
    std::cerr << "kagami report: " << result.error << "\n";
  if (result.exitCode == 0) {
    if (!result.reportPath.empty())
      std::cout << "report: " << result.reportPath << "\n";
    else
      std::cout << result.output;
  }
  return result.exitCode;
}

int cmdSnapshot(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami snapshot: list|show|delete|export required\n";
    return 3;
  }
  cli::SnapshotCliOptions options;
  options.command = argv[2];
  std::string dbPath;
  std::string project;
  for (int i = 3; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printStoreUsage();
      return 0;
    }
    if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (arg == "--json") {
      options.json = true;
    } else if (arg == "--limit") {
      std::string value;
      if (!nextArg(i, argc, argv, arg, value))
        return 3;
      size_t parsed = 0;
      if (!parseLimitArg(value.c_str(), parsed)) {
        std::cerr << "kagami snapshot: invalid --limit: " << value << "\n";
        return 3;
      }
      options.limit = parsed;
    } else if (arg == "--out") {
      if (!nextArg(i, argc, argv, arg, options.out))
        return 3;
    } else if (!arg.empty() && arg[0] != '-') {
      if (options.command == "delete") {
        options.ids.push_back(arg);
      } else if (options.command == "export" && options.id.empty()) {
        options.id = arg;
      } else if (options.command == "export" && options.out.empty()) {
        options.out = arg;
      } else if (options.id.empty()) {
        options.id = arg;
      } else {
        std::cerr << "kagami snapshot: unknown argument '" << arg << "'\n";
        return 3;
      }
    } else {
      std::cerr << "kagami snapshot: unknown option '" << arg << "'\n";
      return 3;
    }
  }

  backend::Store store;
  std::string openError;
  if (const int code =
          cli::openDatabase(store, cli::defaultDbPath(dbPath, project), false, openError)) {
    std::cerr << "kagami snapshot: " << openError << "\n";
    return code;
  }
  auto result = cli::snapshot(store, options);
  store.close();
  if (!result.error.empty())
    std::cerr << "kagami snapshot: " << result.error << "\n";
  if (result.exitCode == 0) {
    if (!result.reportPath.empty())
      std::cout << "snapshot export: " << result.reportPath << "\n";
    else
      std::cout << result.output;
  }
  return result.exitCode;
}

int cmdDiff(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami diff: BASE...TARGET required\n";
    return 3;
  }
  cli::DiffCliOptions options;
  const std::string spec = argv[2];
  size_t separator = spec.find("...");
  size_t separatorSize = 3;
  if (separator == std::string::npos) {
    separator = spec.find("..");
    separatorSize = 2;
  }
  if (separator == std::string::npos) {
    separator = spec.find("->");
    separatorSize = 2;
  }
  if (separator == std::string::npos) {
    separator = spec.find("\xE2\x80\xA6");
    separatorSize = 3;
  }
  if (separator == std::string::npos) {
    std::cerr << "kagami diff: expected BASE...TARGET\n";
    return 3;
  }
  options.base = spec.substr(0, separator);
  options.target = spec.substr(separator + separatorSize);

  std::string dbPath;
  std::string project;
  for (int i = 3; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printStoreUsage();
      return 0;
    }
    if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (arg == "--format") {
      if (!nextArg(i, argc, argv, arg, options.format))
        return 3;
    } else if (arg == "--out") {
      if (!nextArg(i, argc, argv, arg, options.out))
        return 3;
    } else {
      std::cerr << "kagami diff: unknown option '" << arg << "'\n";
      return 3;
    }
  }

  backend::Store store;
  std::string openError;
  if (const int code =
          cli::openDatabase(store, cli::defaultDbPath(dbPath, project), false, openError)) {
    std::cerr << "kagami diff: " << openError << "\n";
    return code;
  }
  auto result = cli::diff(store, options);
  store.close();
  if (!result.error.empty())
    std::cerr << "kagami diff: " << result.error << "\n";
  if (result.exitCode == 0) {
    if (!result.outPath.empty())
      std::cout << "diff: " << result.outPath << "\n";
    else
      std::cout << result.output;
  }
  return result.exitCode;
}

int cmdTriage(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami triage: list|set|log required\n";
    return 3;
  }
  const std::string command = argv[2];
  if (command == "--help" || command == "-h") {
    printTriageUsage();
    return 0;
  }
  cli::TriageOptions options;
  options.command = command;
  std::string dbPath;
  std::string project;
  for (int i = 3; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printTriageUsage();
      return 0;
    }
    if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (arg == "--state") {
      if (!nextArg(i, argc, argv, arg, options.state))
        return 3;
    } else if (arg == "--checker") {
      if (!nextArg(i, argc, argv, arg, options.checker))
        return 3;
    } else if (arg == "--impact") {
      if (!nextArg(i, argc, argv, arg, options.impact))
        return 3;
    } else if (arg == "--comment") {
      if (!nextArg(i, argc, argv, arg, options.comment))
        return 3;
    } else if (arg == "--expires") {
      if (!nextArg(i, argc, argv, arg, options.expires))
        return 3;
    } else if (!arg.empty() && arg[0] != '-') {
      if ((options.command == "set" || options.command == "log") && options.selector.empty()) {
        options.selector = arg;
      } else {
        std::cerr << "kagami triage: unknown argument '" << arg << "'\n";
        return 3;
      }
    } else {
      std::cerr << "kagami triage: unknown option '" << arg << "'\n";
      return 3;
    }
  }

  backend::Store store;
  std::string openError;
  if (const int code =
          cli::openDatabase(store, cli::defaultDbPath(dbPath, project), false, openError)) {
    std::cerr << "kagami triage: " << openError << "\n";
    return code;
  }
  auto result = cli::triage(store, options);
  store.close();
  if (!result.error.empty())
    std::cerr << "kagami triage: " << result.error << "\n";
  if (result.exitCode == 0)
    std::cout << result.output;
  return result.exitCode;
}

int cmdRules(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami rules: list|show|set required\n";
    return 3;
  }
  const std::string command = argv[2];
  if (command == "--help" || command == "-h") {
    std::cout << "Usage:\n"
                 "  kagami rules list [--kind rule|defect|metric] [--enabled]\n"
                 "  kagami rules show <ID|NAME>\n"
                 "  kagami rules set <ID> --enabled=true|false\n";
    return 0;
  }
  cli::RulesOptions options;
  options.command = command;
  std::string dbPath;
  std::string project;
  analysis::CheckerRegistry registry;
  if (!cli::registerDefaultCheckers(registry)) {
    std::cerr << "kagami rules: cannot register default checkers\n";
    return 2;
  }
  for (int i = 3; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      std::cout << "Usage:\n"
                   "  kagami rules list [--kind rule|defect|metric] [--enabled]\n"
                   "  kagami rules show <ID|NAME>\n"
                   "  kagami rules set <ID> --enabled=true|false\n";
      return 0;
    }
    if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (arg == "--kind") {
      if (!nextArg(i, argc, argv, arg, options.kind))
        return 3;
    } else if (arg == "--pack") {
      if (!nextArg(i, argc, argv, arg, options.pack))
        return 3;
    } else if (arg == "--impact") {
      if (!nextArg(i, argc, argv, arg, options.impact))
        return 3;
    } else if (arg == "--integrity") {
      std::string value;
      if (!nextArg(i, argc, argv, arg, value))
        return 3;
      int parsed = 0;
      if (!parseIntArg(value.c_str(), parsed)) {
        std::cerr << "kagami rules: invalid --integrity: " << value << "\n";
        return 3;
      }
      options.integrity = parsed;
    } else if (arg == "--enabled") {
      if (options.command == "list") {
        options.enabledOnly = true;
      } else {
        std::string value;
        if (!nextArg(i, argc, argv, arg, value))
          return 3;
        if (value == "true")
          options.enabled = 1;
        else if (value == "false")
          options.enabled = 0;
        else {
          std::cerr << "kagami rules: invalid --enabled value: " << value << "\n";
          return 3;
        }
      }
    } else if (arg.rfind("--enabled=", 0) == 0) {
      const std::string value = arg.substr(std::string("--enabled=").size());
      if (options.command != "list" && (value == "true" || value == "false")) {
        options.enabled = value == "true" ? 1 : 0;
      } else {
        std::cerr << "kagami rules: invalid --enabled value: " << value << "\n";
        return 3;
      }
    } else if (!arg.empty() && arg[0] != '-') {
      if ((options.command == "show" || options.command == "set") && options.id.empty()) {
        options.id = arg;
      } else {
        std::cerr << "kagami rules: unknown argument '" << arg << "'\n";
        return 3;
      }
    } else {
      std::cerr << "kagami rules: unknown option '" << arg << "'\n";
      return 3;
    }
  }

  const std::string database = cli::defaultDbPath(dbPath, project);
  std::string dbError;
  if (!cli::applyRuleSettings(database, registry, dbError)) {
    std::cerr << "kagami rules: " << dbError << "\n";
    return 2;
  }
  auto result = cli::rules(registry, options);
  if (result.exitCode == 0 && options.command == "set") {
    if (database == ":memory:") {
      std::cerr << "kagami rules: cannot persist the setting in :memory:\n";
      return 3;
    }
    backend::Store store;
    if (const int code = cli::openDatabase(store, database, true, dbError)) {
      std::cerr << "kagami rules: " << dbError << "\n";
      return code;
    }
    if (!store.setRuleEnabled(options.id, options.enabled == 1)) {
      std::cerr << "kagami rules: " << store.error << "\n";
      return 2;
    }
  }
  if (!result.error.empty())
    std::cerr << "kagami rules: " << result.error << "\n";
  if (result.exitCode == 0)
    std::cout << result.output;
  return result.exitCode;
}

int cmdConfig(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "kagami config: show|validate|init required\n";
    return 3;
  }
  const std::string command = argv[2];
  if (command == "--help" || command == "-h") {
    std::cout << "Usage:\n"
                 "  kagami config show <PATH>\n"
                 "  kagami config validate <PATH>\n"
                 "  kagami config init [--template minimal|coverity|misra]\n";
    return 0;
  }
  cli::ConfigOptions options;
  options.command = command;
  for (int i = 3; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      std::cout << "Usage:\n"
                   "  kagami config show <PATH>\n"
                   "  kagami config validate <PATH>\n"
                   "  kagami config init [--template minimal|coverity|misra]\n";
      return 0;
    }
    if (arg == "--path") {
      if (!nextArg(i, argc, argv, arg, options.path))
        return 3;
    } else if (arg == "--template") {
      if (!nextArg(i, argc, argv, arg, options.templateName))
        return 3;
    } else if (!arg.empty() && arg[0] != '-') {
      if (options.path.empty())
        options.path = arg;
      else {
        std::cerr << "kagami config: unknown argument '" << arg << "'\n";
        return 3;
      }
    } else {
      std::cerr << "kagami config: unknown option '" << arg << "'\n";
      return 3;
    }
  }

  auto result = cli::config(options);
  if (!result.error.empty())
    std::cerr << "kagami config: " << result.error << "\n";
  if (result.exitCode == 0)
    std::cout << result.output;
  return result.exitCode;
}

int cmdServe(int argc, char** argv) {
  dashboard::ServeOptions options;
  std::string dbPath;
  std::string project;
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--help" || arg == "-h") {
      printServeUsage();
      return 0;
    }
    if (arg == "--port") {
      std::string value;
      if (!nextArg(i, argc, argv, arg, value))
        return 3;
      unsigned parsed = 0;
      if (!parsePortArg(value.c_str(), parsed)) {
        std::cerr << "kagami serve: invalid port: " << value << "\n";
        return 3;
      }
      options.port = parsed;
    } else if (arg == "--open") {
      options.openBrowser = true;
    } else if (arg == "--once") {
      options.once = true;
    } else if (arg == "--method") {
      if (!nextArg(i, argc, argv, arg, options.method))
        return 3;
    } else if (arg == "--request-body") {
      if (!nextArg(i, argc, argv, arg, options.requestBody))
        return 3;
    } else if (arg == "--request-path") {
      if (!nextArg(i, argc, argv, arg, options.requestPath))
        return 3;
    } else if (arg == "--db") {
      if (!nextArg(i, argc, argv, arg, dbPath))
        return 3;
    } else if (arg == "--project") {
      if (!nextArg(i, argc, argv, arg, project))
        return 3;
    } else if (!arg.empty() && arg[0] != '-' && options.snapshotId.empty()) {
      options.snapshotId = arg;
    } else {
      std::cerr << "kagami serve: unknown option/argument '" << arg << "'\n";
      return 3;
    }
  }

  backend::Store store;
  std::string openError;
  const std::string database = cli::defaultDbPath(dbPath, project);
  if (const int code = cli::openDatabase(store, database, false, openError)) {
    std::cerr << "kagami serve: " << openError << "\n";
    return code;
  }
  if (!options.snapshotId.empty()) {
    const std::string id =
        options.snapshotId == "latest" ? store.latestSnapshotId() : options.snapshotId;
    const auto ids = store.snapshotHistory();
    if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
      std::cerr << "kagami serve: snapshot not found: " << options.snapshotId << "\n";
      return 3;
    }
    options.snapshotId = id;
  }
  analysis::CheckerRegistry registry;
  if (!cli::registerDefaultCheckers(registry)) {
    std::cerr << "kagami serve: cannot register default checkers\n";
    store.close();
    return 2;
  }
  if (!cli::applyRuleSettings(database, registry, openError)) {
    std::cerr << "kagami serve: " << openError << "\n";
    return 2;
  }
  auto result = dashboard::serve(store, registry, options);
  store.close();
  if (!result.error.empty())
    std::cerr << "kagami serve: " << result.error << "\n";
  if (result.exitCode == 0 && !result.output.empty())
    std::cout << result.output;
  return result.exitCode;
}

int cmdParse(int argc, char** argv) {
  std::string file;
  std::vector<std::string> clangArgs;
  bool json = false;
  bool cfg = false;
  bool diag = false;
  bool bench = false;
  int benchN = 0;

  for (int i = 2; i < argc; ++i) {
    std::string a = argv[i];
    if (a == "--json") {
      json = true;
    } else if (a == "--ir") {
      // default
    } else if (a == "--cfg") {
      cfg = true;
    } else if (a == "--diag") {
      diag = true;
    } else if (a == "--bench") {
      bench = true;
      if (i + 1 < argc && std::isdigit(static_cast<unsigned char>(argv[i + 1][0])))
        benchN = std::atoi(argv[++i]);
    } else if (a == "--help" || a == "-h") {
      printUsage();
      return 0;
    } else if (file.empty()) {
      file = a;
    } else {
      clangArgs.push_back(a);
    }
  }
  if (file.empty()) {
    std::cerr << "kagami parse: <file> required\n";
    return 3;
  }

#ifndef KAGAMI_HAVE_CLANG
  (void)json;
  (void)cfg;
  (void)diag;
  (void)clangArgs;
  std::cerr << "kagami: built without libclang frontend "
               "(set -DKAGAMI_LLVM_ROOT=<LLVM install>)\n";
  return 3;
#else
  frontend::ClangFrontend fe;
  frontend::ParseOptions opts;
  opts.clangArgs = clangArgs;
  auto res = fe.parse(file, opts);
  if (!res.ok) {
    std::cerr << "error: " << res.error << "\n";
    return 2;
  }

  if (bench) {
    const int iters = benchN > 0 ? benchN : 5;
    auto t0 = std::chrono::steady_clock::now();
    int nodes = 0;
    for (int i = 0; i < iters; ++i) {
      auto r = fe.parse(file, opts);
      if (!r.ok) {
        std::cerr << "bench: parse failed: " << r.error << "\n";
        return 2;
      }
      nodes = r.tu.arena ? r.tu.arena->nodeCount() : 0;
    }
    auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0)
            .count();
    std::cout << "bench: " << file << " — " << iters << " iters, avg "
              << (static_cast<double>(ms) / iters) << " ms, nodes: " << nodes << "\n";
    return 0;
  }

  const ir::TranslationUnit& tu = res.tu;

  int functions = 0, records = 0, enums = 0, typedefs = 0, vars = 0, namespaces = 0;
  countDecls(tu.root, functions, records, enums, typedefs, vars, namespaces);

  std::cout << "TU " << tu.file << " [" << tu.lang;
  if (!tu.std.empty())
    std::cout << ' ' << tu.std;
  std::cout << "]\n";
  std::cout << "  decls: functions=" << functions << " records=" << records << " enums=" << enums
            << " typedefs=" << typedefs << " vars=" << vars << " namespaces=" << namespaces << "\n";
  std::cout << "  nodes: " << (tu.arena ? tu.arena->nodeCount() : 0)
            << ", diagnostics: " << tu.diagnostics.size() << "\n";

  if (json) {
    std::cout << ir::dumpJson(tu);
  } else {
    std::cout << ir::dumpText(tu);
  }

  if (diag) {
    std::cout << "--- diagnostics ---\n";
    for (const ir::Diagnostic& d : tu.diagnostics) {
      std::cout << severityName(d.severity);
      if (d.loc.valid())
        std::cout << " @" << d.loc.str();
      std::cout << "\n" << d.message << "\n";
    }
  }

  if (cfg) {
    std::cout << "--- CFG ---\n";
    for (ir::Node* fn : ir::collectFunctions(tu)) {
      auto c = midend::buildCfg(fn);
      if (c)
        std::cout << midend::dumpCfgText(*c);
    }
  }
  return 0;
#endif
}

} // namespace

namespace {

int run(int argc, char** argv) {
  if (argc < 2) {
    printUsage();
    return 3;
  }
  const std::string cmd = argv[1];
  if (cmd == "capture")
    return cli::cmdCapture(argc, argv);
  if (cmd == "build")
    return cli::cmdBuild(argc, argv);
  if (cmd == "version") {
    std::cout << KAGAMI_VERSION_STRING << "\n";
#ifdef KAGAMI_HAVE_CLANG
    const CXString llvm = clang_getClangVersion();
    std::cout << "LLVM: " << clang_getCString(llvm) << "\n";
    clang_disposeString(llvm);
#else
    std::cout << "LLVM: none (built without libclang)\n";
#endif
    std::cout << "SQLite: " << sqlite3_libversion() << "\n";
    return 0;
  }
  if (cmd == "serve") {
    return cmdServe(argc, argv);
  }
  if (cmd == "parse") {
    return cmdParse(argc, argv);
  }
  if (cmd == "incremental") {
    return cmdIncremental(argc, argv);
  }
  if (cmd == "corpus") {
    return cmdCorpus(argc, argv);
  }
  if (cmd == "analyze") {
    return cmdAnalyze(argc, argv);
  }
  if (cmd == "report") {
    return cmdReport(argc, argv);
  }
  if (cmd == "snapshot") {
    return cmdSnapshot(argc, argv);
  }
  if (cmd == "diff") {
    return cmdDiff(argc, argv);
  }
  if (cmd == "triage") {
    return cmdTriage(argc, argv);
  }
  if (cmd == "rules") {
    return cmdRules(argc, argv);
  }
  if (cmd == "config") {
    return cmdConfig(argc, argv);
  }
  if (cmd == "ci") {
    return cmdCi(argc, argv);
  }
  if (cmd == "--help" || cmd == "-h" || cmd == "help") {
    printUsage();
    return 0;
  }
  std::cerr << "kagami: unknown command '" << cmd << "'\n";
  printUsage();
  return 3;
}

} // namespace

#ifdef _WIN32
// Wide entry point: argv reaches the program as UTF-8, whatever the codepage.
int wmain(int argc, wchar_t** wargv) {
  SetUnhandledExceptionFilter(crashFilter);
  std::vector<std::string> args;
  for (int i = 0; i < argc; ++i) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
    std::string arg(size > 0 ? size : 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, arg.data(), size, nullptr, nullptr);
    arg.resize(arg.size() - 1);
    args.push_back(std::move(arg));
  }
  // Started by `kagami build` as a compiler: record and forward, nothing else.
  if (const auto code = capture::runCompilerWrapper(args))
    return *code;
  std::vector<char*> argv;
  for (std::string& arg : args)
    argv.push_back(arg.data());
  argv.push_back(nullptr);
  const UINT codepage = GetConsoleOutputCP(); // 0 when there is no console
  if (codepage)
    SetConsoleOutputCP(CP_UTF8);
#ifdef KAGAMI_HAVE_CLANG
  kagami::frontend::prepareLibclang();
#endif
  int code = 0;
  kagami::core::onDeepStack([&] { code = run(argc, argv.data()); });
  std::cout.flush();
  if (codepage)
    SetConsoleOutputCP(codepage);
  return code;
}
#else
int main(int argc, char** argv) {
  if (const auto code = capture::runCompilerWrapper({argv, argv + argc}))
    return *code;
#ifdef KAGAMI_HAVE_CLANG
  kagami::frontend::prepareLibclang();
#endif
  int exitCode = 0;
  kagami::core::onDeepStack([&] { exitCode = run(argc, argv); });
  return exitCode;
}
#endif
