// src/kagami/backend/parallel.h — Backend.Parallel (T-55).
//
// Spec trace: docs/spec/02-architecture.md §7.1/§7.2/§7.4;
// docs/impl/0003 T-55 (depends T-49; T-43 scan and T-54 deterministic
// aggregation conventions).
//
// v0 approach: TU-level worker pool + deterministic aggregation:
//   - ParallelOptions.jobs: 1 = sequential, N = N workers, 0 = auto
//     (hardware concurrency). Workers are capped by the memory budget
//     (bytesPerWorker, default 2 GB) and by the number of TUs.
//   - parallelAnalyze handles already parsed TranslationUnits; the TU and
//     registry must outlive the call. parallelAnalyzeDir adds T-43 scan +
//     libclang parse in each worker. DriverOptions budgets are isolated per
//     TU; no cross-TU shared budget.
//   - T-89: with two or more units a first pass indexes what each offers the
//     others (engine/link.h). The files a unit may depend on are listed with
//     the files it includes.
//   - Workers claim sorted task indices with an atomic counter and write
//     distinct result slots. After join, results are aggregated in path order,
//     stable-sorted by (file,function), and defects are stable-sorted by
//     canonical JSON after run-local defect/snapshot ids are cleared.
//   - ParallelResult.tus is the sorted work list; per-TU errors are sorted by
//     (path,message). Empty input and worker-pool errors use ParallelResult.error.
//   - v0 limitations: current checkers must be thread-safe (the registry is
//     shared read-only); function-level work stealing, mid-end stages and CLI
//     wiring land later (analyze CLI is T-59).

#pragma once

#include "analysis/driver.h"
#include "capture/capture.h"
#include "frontend/clang_frontend.h"
#include "ir/ir.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kagami::backend {

struct ParallelOptions {
  std::string dir;                     ///< T-43 scan root for parallelAnalyzeDir
  std::vector<std::string> extensions; ///< empty → T-43 default TU set
  std::vector<std::string> clangArgs;  ///< forwarded to each frontend parse
  unsigned jobs = 0;                   ///< 0 = auto (default), 1 = sequential, N = workers
  uint64_t memoryBudgetBytes = 24ULL * 1024 * 1024 * 1024; ///< spec default 24 GB
  uint64_t bytesPerWorker = 2ULL * 1024 * 1024 * 1024;     ///< spec default 2 GB/TU
  /// T-89: calls and globals are resolved across the units.
  bool link = true;
  /// T-89: parsed units kept from the indexing pass, in IR nodes (about 600
  /// bytes each); the rest are parsed again. Results do not depend on it.
  size_t linkCacheNodes = 1'500'000;
};

/// T-82: one compilation unit; a file may appear once per configuration.
struct UnitInput {
  std::string path;              ///< source file, absolute
  std::vector<std::string> args; ///< frontend arguments of this unit
  std::string configuration;     ///< label shown for diagnostics, may be empty
  size_t id = 0;                 ///< returned in ParallelResult::unitIds
};

struct ParallelError {
  std::string path;
  std::string message;
};

struct ParallelResult {
  std::vector<std::string> tus;                    ///< sorted TU work list (empty on global error)
  std::vector<analysis::AnalysisResult> results;   ///< canonical aggregate
  std::vector<ParallelError> errors;               ///< sorted per-TU errors
  std::vector<core::TuRecord> incompleteTus;       ///< partial/failed TUs, path order (T-75)
  std::vector<std::string> files;                  ///< sorted TUs and included files
  std::vector<std::vector<std::string>> unitFiles; ///< files of each entry of tus
  std::vector<core::TuRecord> units;               ///< status of each entry of tus
  std::vector<size_t> unitIds;                     ///< UnitInput::id of each entry of tus
  size_t functionsAnalyzed = 0;
  bool budgetExhausted = false;                ///< OR of per-TU partial results
  std::vector<std::string> truncatedFunctions; ///< in TU order
  std::string error;                           ///< global scan/pool error
  unsigned workers = 0;                        ///< effective worker count (0 for no work)
};

/// Effective worker count after jobs/memory/TU-count caps (0 tasks → 0).
unsigned parallelWorkerCount(const ParallelOptions& options, size_t taskCount);

/// Analyze already parsed TUs; paths are sorted before workers are started.
ParallelResult parallelAnalyze(const std::vector<ir::TranslationUnit>& tus,
                               const analysis::CheckerRegistry& registry,
                               const ParallelOptions& options = {},
                               const analysis::DriverOptions& driverOptions = {});

/// T-82: per-unit libclang parse with each unit's own arguments (followed by
/// options.clangArgs). driverOptions.projectRoot should be set.
ParallelResult parallelAnalyzeUnits(std::vector<UnitInput> units, const ParallelOptions& options,
                                    const analysis::CheckerRegistry& registry,
                                    const analysis::DriverOptions& driverOptions = {});

/// T-43 scan → per-TU libclang parse → analysis → deterministic aggregation.
ParallelResult parallelAnalyzeDir(const ParallelOptions& options,
                                  const analysis::CheckerRegistry& registry,
                                  const analysis::DriverOptions& driverOptions = {});

} // namespace kagami::backend
