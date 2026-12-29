// KAGAMI — fuzz harness (Phase 0).
//
// MSVC has no libFuzzer, so the harness is a supervisor/child design with
// its own coverage feedback (see docs/impl/0002):
//
//   kagami_fuzz --fuzz [options]     supervisor: generate/mutate inputs,
//                                    spawn children, watch coverage + crashes
//   kagami_fuzz --batch <dir>        child: parse every file in <dir>,
//                                    printing "PROGRESS i" (flushed) before
//                                    each file and "COV <tokens>" after
//   kagami_fuzz --once <file>        child: parse a single file
//
// Crash locality: the child flushes PROGRESS before parsing, so when it dies
// on input i the supervisor reads the log, finds the last PROGRESS and saves
// exactly that input as a crash reproducer.
//
// Coverage feedback: the frontend records (ns<<24|kind) tokens for cursor /
// type / IR-node kinds (ParseResult::coverage). Inputs that reveal tokens
// unseen so far are kept in the corpus.

#include "fuzz_gen.h"
#include "fuzz_mutate.h"

#include "frontend/clang_frontend.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <dbghelp.h> // requires windows.h first; blank line keeps the sort.

namespace {
LONG WINAPI fuzzCrashFilter(EXCEPTION_POINTERS* ep) {
  void* stack[64];
  USHORT n = CaptureStackBackTrace(0, 64, stack, nullptr);
  std::fprintf(stderr, "=== KAGAMI-FUZZ crash: code 0x%08lX at %p ===\n",
               static_cast<unsigned long>(ep->ExceptionRecord->ExceptionCode),
               ep->ExceptionRecord->ExceptionAddress);
  HANDLE proc = GetCurrentProcess();
  SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
  SymInitialize(proc, nullptr, TRUE);
  for (USHORT i = 0; i < n; ++i) {
    char* buf = static_cast<char*>(std::calloc(sizeof(SYMBOL_INFO) + 1024, 1));
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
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
    std::free(buf);
  }
  return EXCEPTION_EXECUTE_HANDLER;
}
} // namespace
#else
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

using namespace kagami; // frontend:: / fuzz::
using namespace kagami::fuzz;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

size_t fnv1a(const std::string& s) {
  size_t h = 1469598103934665603ULL;
  for (char c : s) {
    h ^= static_cast<unsigned char>(c);
    h *= 1099511628211ULL;
  }
  return h;
}

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void writeFile(const fs::path& p, const std::string& data) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << data;
}

std::string extFor(bool cxx) { return cxx ? ".cpp" : ".c"; }

std::string selfExe() {
#ifdef _WIN32
  char buf[MAX_PATH * 4];
  DWORD n = GetModuleFileNameA(nullptr, buf, static_cast<DWORD>(sizeof(buf)));
  return std::string(buf, n);
#else
  std::error_code ec;
  const fs::path self = fs::read_symlink("/proc/self/exe", ec);
  return ec ? "kagami_fuzz" : self.string();
#endif
}

// ---------------------------------------------------------------------------
// Child modes
// ---------------------------------------------------------------------------

int parseOne(const std::string& path, bool printCov) {
  frontend::ClangFrontend fe;
  frontend::ParseOptions o;
  o.keepGoing = true;
  auto res = fe.parse(path, o);
  if (!res.ok) {
    std::cout << "PARSE-FAIL " << path << "\n";
    return 0; // a parse failure is not a crash
  }
  if (printCov) {
    std::cout << "STATS " << (res.tu.arena ? res.tu.arena->nodeCount() : 0) << " "
              << res.tu.diagnostics.size() << "\n";
    std::cout << "COV";
    for (uint32_t t : res.coverage)
      std::cout << ' ' << std::hex << t << std::dec;
    std::cout << '\n';
    std::cout.flush();
  }
  return 0;
}

int runOnce(const std::string& path) { return parseOne(path, true); }

int runBatch(const std::string& dir) {
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (!e.is_regular_file())
      continue;
    std::string ext = e.path().extension().string();
    if (ext == ".c" || ext == ".cpp")
      files.push_back(e.path());
  }
  std::sort(files.begin(), files.end());
  for (size_t i = 0; i < files.size(); ++i) {
    // Flushed BEFORE parsing: if we die here, the supervisor can map the
    // last PROGRESS index back to this exact file.
    std::cout << "PROGRESS " << i << " " << files[i].string() << "\n";
    std::cout.flush();
    parseOne(files[i].string(), true);
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Supervisor: child process with timeout
// ---------------------------------------------------------------------------

struct ChildResult {
  int code = -1;
  bool timedOut = false;
  bool spawnFailed = false;
};

#ifdef _WIN32
ChildResult runChild(const std::string& exe, const std::string& args, const fs::path& logFile,
                     int timeoutMs) {
  ChildResult r;
  std::string cmdline = "\"" + exe + "\" " + args;
  std::vector<char> buf(cmdline.begin(), cmdline.end());
  buf.push_back('\0');

  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = nullptr;
  sa.bInheritHandle = TRUE;
  HANDLE log = CreateFileA(logFile.string().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (log == INVALID_HANDLE_VALUE) {
    r.spawnFailed = true;
    return r;
  }

  STARTUPINFOA si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdOutput = log;
  si.hStdError = log;
  PROCESS_INFORMATION pi{};
  BOOL ok = CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                           nullptr, &si, &pi);
  if (!ok) {
    CloseHandle(log);
    r.spawnFailed = true;
    return r;
  }

  DWORD w = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(timeoutMs));
  if (w == WAIT_TIMEOUT) {
    TerminateProcess(pi.hProcess, 0xDEADBEEF);
    WaitForSingleObject(pi.hProcess, 5000);
    r.timedOut = true;
  } else {
    DWORD ec = 0;
    GetExitCodeProcess(pi.hProcess, &ec);
    r.code = static_cast<int>(ec);
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  CloseHandle(log);
  return r;
}
#else
ChildResult runChild(const std::string& exe, const std::string& args, const fs::path& logFile,
                     int timeoutMs) {
  ChildResult r;
  // exec: the shell only parses the quoting, so a signal reaches our status.
  const std::string cmd = "exec \"" + exe + "\" " + args;
  const std::string log = logFile.string();
  const pid_t pid = fork();
  if (pid < 0) {
    r.spawnFailed = true;
    return r;
  }
  if (pid == 0) {
    const int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0 || dup2(fd, STDERR_FILENO) < 0)
      _exit(127);
    execl("/bin/sh", "sh", "-c", cmd.c_str(), static_cast<char*>(nullptr));
    _exit(127);
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  int status = 0;
  for (;;) {
    const pid_t done = waitpid(pid, &status, WNOHANG);
    if (done == pid)
      break;
    if (done < 0) {
      r.spawnFailed = true;
      return r;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      kill(pid, SIGKILL);
      waitpid(pid, &status, 0);
      r.timedOut = true;
      return r;
    }
    usleep(10 * 1000);
  }
  r.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
  return r;
}
#endif

// ---------------------------------------------------------------------------
// Supervisor: options + state
// ---------------------------------------------------------------------------

struct Opts {
  std::string corpusDir = "samples/fuzz"; // seed corpus
  std::string outDir = "fuzz-out";
  int batchSize = 100;
  int batchTimeoutSec = 300;
  int timeLimitSec = 0; // 0 = unlimited
  int iters = 0;        // 0 = unlimited
  uint64_t seed = 0;
  std::string lang = "mix"; // c | cpp | mix
  int statsEvery = 16;
  bool seedRandom = false;
};

struct Supervisor {
  Opts o;
  std::mt19937_64 rng;
  fs::path outDir, corpusDir, batchDir, progressFile;
  std::vector<std::string> corpusPool;    // mutation sources
  std::unordered_set<size_t> seenHashes;  // dedup
  std::unordered_set<uint32_t> globalCov; // coverage feedback
  int batches = 0, inputs = 0, crashes = 0, timeouts = 0, parseFails = 0;
  int corpusNew = 0;
  std::chrono::steady_clock::time_point t0;

  std::string makeInput(bool& isCxx) {
    for (int tries = 0; tries < 4; ++tries) {
      bool cxx = o.lang == "cpp" || (o.lang == "c" ? false : (rng() & 1) == 0);
      std::string src;
      if (!corpusPool.empty() && (rng() % 100) < 60) {
        src = corpusPool[rng() % corpusPool.size()];
        int strength = 1 + static_cast<int>(rng() % 6);
        src = mutate(src, rng, strength);
        if (corpusPool.size() > 1 && (rng() % 100) < 15)
          src = splice(src, corpusPool[rng() % corpusPool.size()], rng);
      } else {
        int budget = 20000 + static_cast<int>(rng() % 60000);
        Generator gen(rng, cxx ? Lang::Cxx : Lang::C, budget);
        src = gen.program();
      }
      if (src.empty())
        continue;
      size_t h = fnv1a(src);
      if (seenHashes.count(h))
        continue;
      seenHashes.insert(h);
      isCxx = cxx;
      return src;
    }
    // Duplicates everywhere: accept the last one.
    bool cxx = o.lang == "cpp" || (o.lang == "c" ? false : (rng() & 1) == 0);
    Generator gen(rng, cxx ? Lang::Cxx : Lang::C, 40000);
    isCxx = cxx;
    return gen.program();
  }

  void loadCorpus() {
    // Seeds from --corpus dir.
    if (fs::exists(o.corpusDir)) {
      for (const auto& e : fs::directory_iterator(o.corpusDir)) {
        if (!e.is_regular_file())
          continue;
        std::string ext = e.path().extension().string();
        if (ext != ".c" && ext != ".cpp")
          continue;
        std::string src = readFile(e.path());
        if (src.empty())
          continue;
        size_t h = fnv1a(src);
        if (seenHashes.insert(h).second)
          corpusPool.push_back(std::move(src));
      }
    }
    // Previously saved corpus inputs.
    fs::path saved = outDir / "corpus";
    if (fs::exists(saved)) {
      for (const auto& e : fs::directory_iterator(saved)) {
        if (!e.is_regular_file())
          continue;
        std::string src = readFile(e.path());
        size_t h = fnv1a(src);
        if (seenHashes.insert(h).second)
          corpusPool.push_back(std::move(src));
      }
    }
    std::printf("[fuzz] seed corpus: %zu inputs\n", corpusPool.size());
    std::fflush(stdout);
  }

  /// Parse the child log: returns COV tokens; sets crashIndex (last PROGRESS).
  struct LogInfo {
    std::vector<uint32_t> cov;
    int lastProgress = -1;
    int stats = 0;
  };

  LogInfo readLog() {
    LogInfo info;
    std::ifstream in(progressFile);
    std::string l;
    while (std::getline(in, l)) {
      if (l.rfind("PROGRESS ", 0) == 0) {
        std::istringstream ss(l.substr(9));
        ss >> info.lastProgress;
      } else if (l.rfind("COV", 0) == 0) {
        std::istringstream ss(l.substr(3));
        unsigned int tok = 0;
        while (ss >> std::hex >> tok)
          info.cov.push_back(tok);
      } else if (l.rfind("PARSE-FAIL", 0) == 0) {
        ++parseFails;
      }
    }
    return info;
  }

  void runBatchFiles() {
    fs::create_directories(batchDir);
    for (const auto& e : fs::directory_iterator(batchDir))
      fs::remove(e.path());

    std::vector<std::pair<fs::path, std::string>> written; // (path, source)
    for (int j = 0; j < o.batchSize; ++j) {
      bool cxx = false;
      std::string src = makeInput(cxx);
      fs::path p = batchDir / (fmtIdx(j) + extFor(cxx));
      writeFile(p, src);
      written.push_back({p, std::move(src)});
      ++inputs;
    }

    ChildResult cr = runChild(selfExe(), "--batch \"" + batchDir.string() + "\"", progressFile,
                              o.batchTimeoutSec * 1000);
    ++batches;

    if (cr.spawnFailed) {
      std::fprintf(stderr, "[fuzz] FATAL: spawn failed\n");
      std::exit(2);
    }

    if (cr.timedOut) {
      ++timeouts;
      fs::path dst = outDir / ("timeout-" + std::to_string(timeouts));
      std::error_code ec;
      fs::rename(batchDir, dst);
      fs::create_directories(batchDir);
      std::printf("[fuzz] batch %d TIMEOUT (%ds) → %s\n", batches, o.batchTimeoutSec,
                  dst.string().c_str());
      std::fflush(stdout);
      return;
    }

    LogInfo info = readLog();

    if (cr.code != 0) {
      // Crash: find the input from the last PROGRESS line.
      ++crashes;
      int idx = info.lastProgress;
      if (idx >= 0 && idx < static_cast<int>(written.size())) {
        const auto& [p, src] = written[idx];
        fs::path dst = outDir / ("crash-" + std::to_string(crashes) + p.extension().string());
        std::string header = "/* KAGAMI-FUZZ crash: batch " + std::to_string(batches) + " idx " +
                             std::to_string(idx) + " exit 0x" +
                             [&] {
                               char b[16];
                               std::snprintf(b, sizeof(b), "%08x", static_cast<unsigned>(cr.code));
                               return std::string(b);
                             }() +
                             " */\n";
        writeFile(dst, header + src);
        std::printf("[fuzz] batch %d CRASH exit=0x%08x idx=%d → %s\n", batches,
                    static_cast<unsigned>(cr.code), idx, dst.string().c_str());
      } else {
        std::printf("[fuzz] batch %d CRASH exit=0x%08x (no PROGRESS line)\n", batches,
                    static_cast<unsigned>(cr.code));
      }
      std::fflush(stdout);
      return;
    }

    // Coverage feedback.
    int fresh = 0;
    for (uint32_t t : info.cov) {
      if (globalCov.insert(t).second)
        ++fresh;
    }
    if (fresh > 0) {
      corpusNew += fresh;
      fs::path cd = outDir / "corpus";
      fs::create_directories(cd);
      for (const auto& [p, src] : written) {
        fs::path dst = cd / p.filename();
        writeFile(dst, src);
        if (corpusPool.size() < 4000) {
          corpusPool.push_back(src);
        }
      }
    }
  }

  static std::string fmtIdx(int j) {
    char b[16];
    std::snprintf(b, sizeof(b), "%05d", j);
    return b;
  }

  void run() {
    outDir = o.outDir;
    fs::create_directories(outDir);
    batchDir = outDir / "batch";
    progressFile = outDir / "progress.log";
    loadCorpus();

    auto deadline = (o.timeLimitSec > 0)
                        ? std::chrono::steady_clock::now() + std::chrono::seconds(o.timeLimitSec)
                        : (std::chrono::steady_clock::time_point::max)();

    std::printf("[fuzz] start: batch-size=%d timeout=%ds lang=%s out=%s seed=%llu%s%s\n",
                o.batchSize, o.batchTimeoutSec, o.lang.c_str(), o.outDir.c_str(),
                static_cast<unsigned long long>(o.seed), o.iters ? " iters" : "",
                o.timeLimitSec ? " time-limit" : "");
    std::fflush(stdout);

    while (true) {
      if (o.iters > 0 && batches >= o.iters)
        break;
      if (std::chrono::steady_clock::now() >= deadline)
        break;
      runBatchFiles();
      if (batches % o.statsEvery == 0) {
        auto el =
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0)
                .count();
        std::printf("[fuzz] batch=%d inputs=%d cov=%zu(+%d) crashes=%d timeouts=%d parse-fails=%d "
                    "corpus=%zu elapsed=%llds rate=%.0f/s\n",
                    batches, inputs, globalCov.size(), corpusNew, crashes, timeouts, parseFails,
                    corpusPool.size(), static_cast<long long>(el),
                    el > 0 ? inputs / static_cast<double>(el) : 0.0);
        std::fflush(stdout);
      }
    }

    auto el =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0)
            .count();
    std::printf("[fuzz] done: batches=%d inputs=%d cov=%zu crashes=%d timeouts=%d elapsed=%llds\n",
                batches, inputs, globalCov.size(), crashes, timeouts, static_cast<long long>(el));
    std::printf("[fuzz] exit: %s\n", crashes > 0 ? "CRASHES FOUND" : "clean");
  }
};

// ---------------------------------------------------------------------------
// CLI
// ---------------------------------------------------------------------------

void printUsage() {
  std::printf("KAGAMI fuzz harness (Phase 0)\n"
              "\n"
              "Usage:\n"
              "  kagami_fuzz --fuzz [options]     supervisor\n"
              "  kagami_fuzz --batch <dir>        child: parse dir, PROGRESS/COV log\n"
              "  kagami_fuzz --once <file>        child: parse one file\n"
              "\n"
              "Supervisor options:\n"
              "  --corpus <dir>           seed corpus (default samples/fuzz)\n"
              "  --out <dir>              output dir (default fuzz-out)\n"
              "  --batch-size <n>         inputs per child spawn (default 100)\n"
              "  --batch-timeout-sec <n>  child kill timeout (default 300)\n"
              "  --time-limit-sec <n>     wall-clock limit, 0 = unlimited\n"
              "  --iters <n>              batch count limit, 0 = unlimited\n"
              "  --seed <n>               RNG seed (reproducible runs)\n"
              "  --lang c|cpp|mix         generated program language (default mix)\n"
              "  --stats-every <n>        progress line period (default 16)\n"
              "\n"
              "Exit: 0 = clean, 1 = crashes found, 2 = usage/spawn error\n");
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
  SetUnhandledExceptionFilter(fuzzCrashFilter);
#endif
  if (argc < 2) {
    printUsage();
    return 2;
  }

  const std::string mode = argv[1];

  if (mode == "--once" && argc >= 3)
    return runOnce(argv[2]);

  if (mode == "--batch" && argc >= 3)
    return runBatch(argv[2]);

  if (mode == "--fuzz") {
    Supervisor sup;
    for (int i = 2; i < argc; ++i) {
      std::string a = argv[i];
      auto next = [&](const char* name) -> std::string {
        if (i + 1 >= argc) {
          std::fprintf(stderr, "kagami_fuzz: %s requires a value\n", name);
          std::exit(2);
        }
        return argv[++i];
      };
      if (a == "--corpus")
        sup.o.corpusDir = next("--corpus");
      else if (a == "--out")
        sup.o.outDir = next("--out");
      else if (a == "--batch-size")
        sup.o.batchSize = (std::max)(1, std::atoi(next("--batch-size").c_str()));
      else if (a == "--batch-timeout-sec")
        sup.o.batchTimeoutSec = std::atoi(next("--batch-timeout-sec").c_str());
      else if (a == "--time-limit-sec")
        sup.o.timeLimitSec = std::atoi(next("--time-limit-sec").c_str());
      else if (a == "--iters")
        sup.o.iters = std::atoi(next("--iters").c_str());
      else if (a == "--seed")
        sup.o.seed = std::strtoull(next("--seed").c_str(), nullptr, 10);
      else if (a == "--lang")
        sup.o.lang = next("--lang");
      else if (a == "--stats-every")
        sup.o.statsEvery = (std::max)(1, std::atoi(next("--stats-every").c_str()));
      else {
        std::fprintf(stderr, "kagami_fuzz: unknown option '%s'\n", a.c_str());
        return 2;
      }
    }
    if (sup.o.seed == 0) {
      std::random_device rd;
      sup.o.seed = (static_cast<uint64_t>(rd()) << 32) | rd();
    }
    sup.rng.seed(sup.o.seed);
    sup.t0 = std::chrono::steady_clock::now();
    sup.run();
    return sup.crashes > 0 ? 1 : 0;
  }

  printUsage();
  return 2;
}