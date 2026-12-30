// src/kagami/backend/parallel.cpp — Backend.Parallel (T-55).

#include "backend/parallel.h"

#include "backend/fingerprint.h"
#include "core/path.h"
#include "engine/link.h"
#include "ir/ir_dump.h" // collectFunctions

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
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

/// One unit, parsed: what a worker analyses.
struct Parsed {
  std::unique_ptr<ir::TranslationUnit> owned; ///< parsed here
  const ir::TranslationUnit* tu = nullptr;    ///< null: see error
  WorkerResult result;                        ///< status, files, error
};

struct WorkItem {
  std::string path;
  std::function<Parsed(bool linkage)> parse;
};

Parsed parseDirect(const ir::TranslationUnit* tu) {
  Parsed out;
  out.tu = tu;
  if (!tu)
    out.result.error = "null translation unit";
  return out;
}

Parsed parseDir(const std::string& path, const std::vector<std::string>& clangArgs,
                const analysis::DriverOptions& driverOptions, bool linkage) {
  Parsed out;
#ifdef KAGAMI_HAVE_CLANG
  frontend::ClangFrontend frontend;
  frontend::ParseOptions parseOptions;
  parseOptions.clangArgs = clangArgs;
  parseOptions.skipSystemHeaderBodies = !driverOptions.systemHeaders;
  parseOptions.linkage = linkage;
  auto parsed = frontend.parse(path, parseOptions);
  out.result.tu.status = parsed.status;
  out.result.tu.diagnostics = std::move(parsed.errors);
  out.result.files = std::move(parsed.files);
  if (!parsed.ok) {
    out.result.error = parsed.error.empty() ? "parse failed: " + path : parsed.error;
    return out;
  }
  out.owned = std::make_unique<ir::TranslationUnit>(std::move(parsed.tu));
  out.tu = out.owned.get();
#else
  (void)path;
  (void)clangArgs;
  (void)driverOptions;
  (void)linkage;
  out.result.error = "built without libclang frontend";
#endif
  return out;
}

WorkerResult analyze(Parsed parsed, const analysis::CheckerRegistry& registry,
                     const analysis::DriverOptions& driverOptions) {
  WorkerResult out = std::move(parsed.result);
  if (!parsed.tu)
    return out;
  try {
    out.driver = analysis::runAnalysis(*parsed.tu, registry, driverOptions);
  } catch (const std::exception& e) {
    out.error = e.what();
  } catch (...) {
    out.error = "unknown worker exception";
  }
  return out;
}

/// `task(i)` for each i below `count`, on `workers` threads. False when a
/// thread could not be started (the work is done all the same).
bool forEach(size_t count, unsigned workers, const std::function<void(size_t)>& task) {
  std::atomic<size_t> next{0};
  auto work = [&]() {
    for (;;) {
      const size_t index = next.fetch_add(1, std::memory_order_relaxed);
      if (index >= count)
        return;
      task(index);
    }
  };
  bool started = true;
  if (workers == 1) {
    work(); // jobs=1: deterministic sequential path
  } else {
    std::vector<std::thread> threads;
    threads.reserve(workers - 1);
    try {
      for (unsigned i = 1; i < workers; ++i)
        threads.emplace_back(work);
    } catch (...) {
      started = false;
    }
    work(); // the calling thread is also a worker
    for (std::thread& thread : threads) {
      if (thread.joinable())
        thread.join();
    }
  }
  return started;
}

/// T-89: the first pass. Index what every unit offers, and keep as many of the
/// parsed units as the budget allows.
bool indexUnits(const std::vector<WorkItem>& items, const ParallelOptions& options,
                unsigned workers, engine::LinkIndex& index,
                std::vector<std::optional<Parsed>>& kept) {
  std::atomic<size_t> held{0};
  const bool started = forEach(items.size(), workers, [&](size_t i) {
    try {
      Parsed parsed = items[i].parse(true);
      if (!parsed.tu) {
        kept[i] = std::move(parsed); // nothing to parse again
        return;
      }
      const ir::TranslationUnit& tu = *parsed.tu;
      const auto incomplete = analysis::incompleteFunctions(tu, ir::collectFunctions(tu));
      const bool complete =
          parsed.result.tu.status == core::TuStatus::Complete && incomplete.empty();
      index.set(i, engine::exportUnit(tu, incomplete, complete));
      const size_t nodes = tu.arena ? static_cast<size_t>(tu.arena->nodeCount()) : 0;
      if (held.fetch_add(nodes) + nodes <= options.linkCacheNodes)
        kept[i] = std::move(parsed);
      else
        held.fetch_sub(nodes);
    } catch (...) {
      // The second pass meets the same failure and reports it.
    }
  });
  index.seal();
  return started;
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

/// T-89: a defect in another unit's function is reported once: by the unit of
/// that function when it sees it too, else by the first caller's.
void mergeImported(std::vector<analysis::AnalysisResult>& results) {
  std::unordered_map<std::string, std::string> fileKeys;
  const auto fileKey = [&](const std::string& file) -> const std::string& {
    auto [it, inserted] = fileKeys.emplace(file, std::string());
    if (inserted)
      it->second = core::pathKey(file);
    return it->second;
  };
  const auto position = [&](const analysis::Defect& d) {
    return d.checker.id + '\n' + fileKey(d.location.file) + '\n' + std::to_string(d.location.line) +
           ':' + std::to_string(d.location.column) + '\n' + d.function;
  };
  bool any = false;
  for (const analysis::AnalysisResult& result : results)
    any = any || result.imported;
  if (!any)
    return;
  std::map<std::string, analysis::Defect*> own;
  std::map<std::pair<std::string, std::string>, size_t> rows; // (file, function)
  for (size_t r = 0; r < results.size(); ++r) {
    if (results[r].imported)
      continue;
    rows.emplace(std::make_pair(fileKey(results[r].file), results[r].function), r);
    for (analysis::Defect& d : results[r].defects)
      own.emplace(position(d), &d);
  }
  // First what the callers add, then where it goes: `own` points into rows.
  std::map<std::string, analysis::Defect> added; // by position
  std::map<std::string, std::pair<std::string, std::string>> rowOf;
  for (analysis::AnalysisResult& result : results) {
    if (!result.imported)
      continue;
    for (analysis::Defect& d : result.defects) {
      const std::string at = position(d);
      analysis::Defect* first = nullptr;
      if (const auto it = own.find(at); it != own.end())
        first = it->second;
      else if (const auto seen = added.find(at); seen != added.end())
        first = &seen->second;
      if (first) {
        first->occurrenceTus.insert(first->occurrenceTus.end(), d.occurrenceTus.begin(),
                                    d.occurrenceTus.end());
        continue;
      }
      rowOf.emplace(at, std::make_pair(fileKey(result.file), result.function));
      added.emplace(at, std::move(d));
    }
    result.defects.clear();
  }
  for (auto& [at, defect] : added) {
    const auto [row, fresh] = rows.emplace(rowOf.at(at), results.size());
    if (fresh) {
      analysis::AnalysisResult result;
      result.function = defect.function;
      result.file = defect.location.file;
      results.push_back(std::move(result));
    }
    results[row->second].defects.push_back(std::move(defect));
  }
  std::erase_if(results,
                [](const analysis::AnalysisResult& r) { return r.imported && r.defects.empty(); });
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

ParallelResult runParallel(std::vector<WorkItem> items, const ParallelOptions& options,
                           const analysis::CheckerRegistry& registry,
                           const analysis::DriverOptions& driverOptions) {
  ParallelResult out;
  if (items.empty()) {
    out.error = "no TU entries";
    return out;
  }
  for (const WorkItem& item : items)
    out.tus.push_back(item.path);

  out.workers = parallelWorkerCount(options, items.size());
  std::vector<WorkerResult> workerResults(items.size());
  std::vector<std::optional<Parsed>> kept(items.size());
  const bool linked = options.link && items.size() > 1;
  engine::LinkIndex index(items.size());
  bool started = !linked || indexUnits(items, options, out.workers, index, kept);
  started = forEach(items.size(), out.workers,
                    [&](size_t i) {
                      try {
                        analysis::DriverOptions unit = driverOptions;
                        if (linked) {
                          unit.link = &index;
                          unit.unit = i;
                        }
                        Parsed parsed = kept[i] ? std::move(*kept[i]) : items[i].parse(linked);
                        kept[i].reset();
                        workerResults[i] = analyze(std::move(parsed), registry, unit);
                        if (linked) {
                          for (const size_t other : index.dependencies(i))
                            workerResults[i].files.push_back(items[other].path);
                        }
                      } catch (const std::exception& e) {
                        workerResults[i].error = e.what();
                      } catch (...) {
                        workerResults[i].error = "unknown worker exception";
                      }
                    }) &&
            started;
  if (!started)
    out.error = "cannot create worker thread";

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
  mergeImported(out.results);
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
    items.push_back({item.tu->file, [tu = item.tu](bool) { return parseDirect(tu); }});
  }
  return runParallel(std::move(items), options, registry, driverOptions);
}

ParallelResult parallelAnalyzeUnits(std::vector<UnitInput> units, const ParallelOptions& options,
                                    const analysis::CheckerRegistry& registry,
                                    const analysis::DriverOptions& driverOptions) {
  std::sort(units.begin(), units.end(), [](const UnitInput& a, const UnitInput& b) {
    return std::tie(a.path, a.args) < std::tie(b.path, b.args);
  });
  std::vector<WorkItem> items;
  for (const UnitInput& unit : units) {
    items.push_back({unit.path, [&unit, &options, &driverOptions](bool linkage) {
                       std::vector<std::string> args = unit.args;
                       args.insert(args.end(), options.clangArgs.begin(), options.clangArgs.end());
                       Parsed out = parseDir(unit.path, args, driverOptions, linkage);
                       out.result.tu.configuration = unit.configuration;
                       return out;
                     }});
  }
  ParallelResult out = runParallel(std::move(items), options, registry, driverOptions);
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
    items.push_back({path, [path, &options, &rooted](bool linkage) {
                       return parseDir(path, options.clangArgs, rooted, linkage);
                     }});
  }
  return runParallel(std::move(items), options, registry, rooted);
#endif
}

} // namespace kagami::backend
