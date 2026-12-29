// src/kagami/backend/parallel.cpp — Backend.Parallel (T-55).

#include "backend/parallel.h"

#include "backend/fingerprint.h"
#include "core/path.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace kagami::backend {

namespace {

struct WorkerResult {
  analysis::DriverResult driver;
  std::string error;
  core::TuRecord tu;              ///< status/diagnostics of the parse
  std::vector<std::string> files; ///< TU and included files
};

using WorkerFn = std::function<WorkerResult()>;

struct WorkItem {
  std::string path;
  WorkerFn run;
};

WorkerResult runDirect(const ir::TranslationUnit* tu, const analysis::CheckerRegistry& registry,
                       const analysis::DriverOptions& driverOptions) {
  WorkerResult out;
  if (!tu) {
    out.error = "null translation unit";
    return out;
  }
  try {
    out.driver = analysis::runAnalysis(*tu, registry, driverOptions);
  } catch (const std::exception& e) {
    out.error = e.what();
  } catch (...) {
    out.error = "unknown worker exception";
  }
  return out;
}

WorkerResult runDir(const std::string& path, const std::vector<std::string>& clangArgs,
                    const analysis::CheckerRegistry& registry,
                    const analysis::DriverOptions& driverOptions) {
  WorkerResult out;
#ifdef KAGAMI_HAVE_CLANG
  frontend::ClangFrontend frontend;
  frontend::ParseOptions parseOptions;
  parseOptions.clangArgs = clangArgs;
  parseOptions.skipSystemHeaderBodies = !driverOptions.systemHeaders;
  auto parsed = frontend.parse(path, parseOptions);
  out.tu.status = parsed.status;
  out.tu.diagnostics = std::move(parsed.errors);
  out.files = std::move(parsed.files);
  if (!parsed.ok) {
    out.error = parsed.error.empty() ? "parse failed: " + path : parsed.error;
    return out;
  }
  try {
    out.driver = analysis::runAnalysis(parsed.tu, registry, driverOptions);
  } catch (const std::exception& e) {
    out.error = e.what();
  } catch (...) {
    out.error = "unknown worker exception";
  }
#else
  (void)path;
  (void)clangArgs;
  (void)registry;
  (void)driverOptions;
  out.error = "built without libclang frontend";
#endif
  return out;
}

void canonicalize(ParallelResult& out) {
  // Aggregation order is semantic, never worker completion order. Stable
  // sorting preserves input order for exact duplicates.
  std::stable_sort(out.results.begin(), out.results.end(),
                   [](const analysis::AnalysisResult& a, const analysis::AnalysisResult& b) {
                     return std::tie(a.file, a.function) < std::tie(b.file, b.function);
                   });
  for (analysis::AnalysisResult& result : out.results) {
    for (analysis::Defect& defect : result.defects) {
      // Run-local identity and snapshot fields are not report identity (ADR D4).
      defect.id.clear();
      defect.firstSnapshot.clear();
      defect.lastSnapshot.clear();
    }
    std::stable_sort(result.defects.begin(), result.defects.end(),
                     [](const analysis::Defect& a, const analysis::Defect& b) {
                       return analysis::defectToJson(a) < analysis::defectToJson(b);
                     });
  }
  std::stable_sort(out.errors.begin(), out.errors.end(),
                   [](const ParallelError& a, const ParallelError& b) {
                     return std::tie(a.path, a.message) < std::tie(b.path, b.message);
                   });
  std::sort(out.tus.begin(), out.tus.end());
}

/// T-81: a header defect found through several TUs is kept once. The survivor
/// is the first in canonical (path) order, so it does not depend on --jobs.
void mergeDuplicates(std::vector<analysis::AnalysisResult>& results) {
  std::unordered_map<std::string, std::string> fileKeys;
  std::map<std::string, std::pair<size_t, size_t>> seen; // key → (result, defect)
  for (size_t r = 0; r < results.size(); ++r) {
    std::vector<analysis::Defect> kept;
    for (analysis::Defect& d : results[r].defects) {
      auto [file, inserted] = fileKeys.emplace(d.location.file, std::string());
      if (inserted)
        file->second = core::pathKey(d.location.file);
      std::string key = d.checker.id + '\n' + file->second + '\n' +
                        std::to_string(d.location.line) + ':' + std::to_string(d.location.column) +
                        '\n' + d.function;
      for (const std::string& note : d.notes) // the message
        key += '\n' + note;
      const auto [first, fresh] = seen.emplace(std::move(key), std::make_pair(r, kept.size()));
      if (fresh) {
        kept.push_back(std::move(d));
        continue;
      }
      analysis::Defect& survivor = first->second.first == r
                                       ? kept[first->second.second]
                                       : results[first->second.first].defects[first->second.second];
      std::vector<std::string>& tus = survivor.occurrenceTus;
      tus.insert(tus.end(), d.occurrenceTus.begin(), d.occurrenceTus.end());
    }
    results[r].defects = std::move(kept);
  }
  for (analysis::AnalysisResult& result : results) {
    for (analysis::Defect& d : result.defects) {
      std::vector<std::string>& tus = d.occurrenceTus;
      std::sort(tus.begin(), tus.end());
      tus.erase(std::unique(tus.begin(), tus.end()), tus.end());
      if (tus.size() < 2)
        tus.clear();
    }
  }
}

ParallelResult runParallel(std::vector<WorkItem> items, const ParallelOptions& options) {
  ParallelResult out;
  if (items.empty()) {
    out.error = "no TU entries";
    return out;
  }
  for (const WorkItem& item : items)
    out.tus.push_back(item.path);

  out.workers = parallelWorkerCount(options, items.size());
  std::vector<WorkerResult> workerResults(items.size());
  std::atomic<size_t> next{0};
  auto work = [&]() {
    for (;;) {
      const size_t index = next.fetch_add(1, std::memory_order_relaxed);
      if (index >= items.size())
        return;
      try {
        workerResults[index] = items[index].run();
      } catch (const std::exception& e) {
        workerResults[index].error = e.what();
      } catch (...) {
        workerResults[index].error = "unknown worker exception";
      }
    }
  };

  if (out.workers == 1) {
    work(); // jobs=1: deterministic sequential path
  } else {
    std::vector<std::thread> threads;
    threads.reserve(out.workers - 1);
    bool poolError = false;
    try {
      for (unsigned i = 1; i < out.workers; ++i)
        threads.emplace_back(work);
    } catch (...) {
      poolError = true;
    }
    work(); // the calling thread is also a worker
    for (std::thread& thread : threads) {
      if (thread.joinable())
        thread.join();
    }
    if (poolError)
      out.error = "cannot create worker thread";
  }

  // Aggregate by sorted task index, not by completion order.
  for (size_t i = 0; i < items.size(); ++i) {
    WorkerResult& worker = workerResults[i];
    if (!worker.error.empty()) {
      out.errors.push_back({items[i].path, worker.error});
      worker.tu.status = core::TuStatus::Failed;
      if (worker.tu.diagnostics.empty())
        worker.tu.diagnostics.push_back({"fatal", items[i].path, 0, 0, worker.error});
    }
    if (worker.tu.status != core::TuStatus::Complete) {
      worker.tu.file = items[i].path;
      out.incompleteTus.push_back(worker.tu);
    }
    worker.tu.file = items[i].path;
    out.units.push_back(worker.tu.status == core::TuStatus::Complete ? core::TuRecord{items[i].path}
                                                                     : out.incompleteTus.back());
    out.unitFiles.push_back(worker.files); // items are in tus order
    out.files.push_back(items[i].path);
    for (std::string& file : worker.files)
      out.files.push_back(std::move(file));
    out.functionsAnalyzed += worker.driver.functionsAnalyzed;
    out.budgetExhausted = out.budgetExhausted || worker.driver.budgetExhausted;
    for (std::string& name : worker.driver.truncatedFunctions)
      out.truncatedFunctions.push_back(std::move(name));
    for (analysis::AnalysisResult& result : worker.driver.results) {
      for (analysis::Defect& defect : result.defects)
        defect.occurrenceTus = {items[i].path};
      out.results.push_back(std::move(result));
    }
  }
  canonicalize(out);
  mergeDuplicates(out.results);
  assignFingerprints(out.results); // over all TUs, one per surviving defect
  std::sort(out.files.begin(), out.files.end());
  out.files.erase(std::unique(out.files.begin(), out.files.end()), out.files.end());
  return out;
}

} // namespace

unsigned parallelWorkerCount(const ParallelOptions& options, size_t taskCount) {
  if (taskCount == 0)
    return 0;
  uint64_t requested = options.jobs;
  if (requested == 0) {
    const unsigned hardware = std::thread::hardware_concurrency();
    requested = hardware ? hardware : 1;
  }
  if (requested == 0)
    requested = 1;

  if (options.bytesPerWorker != 0) {
    const uint64_t allowed = options.memoryBudgetBytes / options.bytesPerWorker;
    if (allowed == 0) {
      requested = 1; // always make progress, even with a tiny budget
    } else {
      requested = std::min(requested, allowed);
    }
  }
  if (requested > taskCount)
    requested = taskCount;
  if (requested == 0)
    requested = 1;
  requested = std::min<uint64_t>(requested, std::numeric_limits<unsigned>::max());
  return static_cast<unsigned>(requested);
}

ParallelResult parallelAnalyze(const std::vector<ir::TranslationUnit>& tus,
                               const analysis::CheckerRegistry& registry,
                               const ParallelOptions& options,
                               const analysis::DriverOptions& driverOptions) {
  struct DirectItem {
    const ir::TranslationUnit* tu;
    size_t inputIndex;
  };
  std::vector<DirectItem> ordered;
  for (size_t i = 0; i < tus.size(); ++i)
    ordered.push_back({&tus[i], i});
  std::sort(ordered.begin(), ordered.end(), [](const DirectItem& a, const DirectItem& b) {
    if (a.tu->file != b.tu->file)
      return a.tu->file < b.tu->file;
    return a.inputIndex < b.inputIndex; // duplicate paths retain input order
  });

  std::vector<WorkItem> items;
  for (const DirectItem& item : ordered) {
    items.push_back({item.tu->file, [tu = item.tu, &registry, &driverOptions]() {
                       return runDirect(tu, registry, driverOptions);
                     }});
  }
  return runParallel(std::move(items), options);
}

ParallelResult parallelAnalyzeUnits(std::vector<UnitInput> units, const ParallelOptions& options,
                                    const analysis::CheckerRegistry& registry,
                                    const analysis::DriverOptions& driverOptions) {
  std::sort(units.begin(), units.end(), [](const UnitInput& a, const UnitInput& b) {
    return std::tie(a.path, a.args) < std::tie(b.path, b.args);
  });
  std::vector<WorkItem> items;
  for (const UnitInput& unit : units) {
    items.push_back({unit.path, [&unit, &options, &registry, &driverOptions]() {
                       std::vector<std::string> args = unit.args;
                       args.insert(args.end(), options.clangArgs.begin(), options.clangArgs.end());
                       WorkerResult out = runDir(unit.path, args, registry, driverOptions);
                       out.tu.configuration = unit.configuration;
                       return out;
                     }});
  }
  ParallelResult out = runParallel(std::move(items), options);
  for (const UnitInput& unit : units)
    out.unitIds.push_back(unit.id);
  return out;
}

ParallelResult parallelAnalyzeDir(const ParallelOptions& options,
                                  const analysis::CheckerRegistry& registry,
                                  const analysis::DriverOptions& driverOptions) {
#ifndef KAGAMI_HAVE_CLANG
  ParallelResult out;
  out.error = "built without libclang frontend";
  return out;
#else
  capture::ScanOptions scanOptions;
  scanOptions.dir = options.dir;
  scanOptions.extensions = options.extensions;
  auto scanned = capture::scanDir(scanOptions);
  std::vector<std::string> paths;
  for (const capture::ScanEntry& entry : scanned.entries) {
    if (entry.tu)
      paths.push_back(entry.path);
  }
  std::sort(paths.begin(), paths.end());
  if (paths.empty()) {
    ParallelResult out;
    out.error = "no TU entries";
    return out;
  }

  analysis::DriverOptions rooted = driverOptions;
  if (rooted.projectRoot.empty())
    rooted.projectRoot = options.dir;
  std::vector<WorkItem> items;
  for (const std::string& path : paths) {
    items.push_back({path, [path, &options, &registry, &rooted]() {
                       return runDir(path, options.clangArgs, registry, rooted);
                     }});
  }
  return runParallel(std::move(items), options);
#endif
}

} // namespace kagami::backend
