// KAGAMI — CLI (Phase 0 spike).
//
//   kagami version
//   kagami analyze <DIR> --out <PATH> [--format json|html|sarif]
//   kagami parse <file> [clang args...] [options]

#include "cli/analyze.h"
#include "core/version.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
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
               "  kagami analyze <DIR> --out <PATH> [--format json|html|sarif]\n"
               "  kagami parse <file> [options] [clang args...]\n"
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
               "  kagami analyze <DIR> --out <PATH> [options]\n"
               "\n"
               "Options:\n"
               "  --dir <DIR>          scan root (or pass DIR positionally)\n"
               "  --out <PATH>         exact JSON/HTML/SARIF report path (required)\n"
               "  --format <FORMAT>    json (default), html, or sarif\n"
               "  --min-integrity <1-4> report integrity filter\n"
               "  --jobs <N>           1=sequential, 0=auto, N=workers (default: 1)\n"
               "  --extension <EXT>    additional TU extension (repeatable)\n"
               "  --clang-arg <ARG>    forwarded frontend argument (repeatable)\n"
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

int cmdAnalyze(int argc, char** argv) {
  cli::AnalyzeOptions options;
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
    } else if (arg == "--out") {
      if (!nextValue(i, arg, options.out))
        return 3;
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
  auto result = cli::analyzeDir(options, registry);
  if (!result.error.empty())
    std::cerr << "kagami analyze: " << result.error << "\n";
  if (result.exitCode == 0) {
    std::cout << "analyze: " << result.functionsAnalyzed << " functions, " << result.defectsReported
              << " defects reported, " << result.defectsFiltered << " filtered\n"
              << "report: " << result.reportPath << "\n";
  }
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

int main(int argc, char** argv) {
#ifdef _WIN32
  SetUnhandledExceptionFilter(crashFilter);
#endif
  if (argc < 2) {
    printUsage();
    return 3;
  }
  const std::string cmd = argv[1];
  if (cmd == "version") {
    std::cout << KAGAMI_VERSION_STRING << "\n";
    return 0;
  }
  if (cmd == "parse") {
    return cmdParse(argc, argv);
  }
  if (cmd == "analyze") {
    return cmdAnalyze(argc, argv);
  }
  if (cmd == "--help" || cmd == "-h" || cmd == "help") {
    printUsage();
    return 0;
  }
  std::cerr << "kagami: unknown command '" << cmd << "'\n";
  printUsage();
  return 3;
}