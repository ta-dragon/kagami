// src/kagami/cli/triage.h — triage / rules / config CLI (T-61).
//
// Spec trace: docs/spec/04-interfaces.md §1.9–1.11;
// docs/impl/0003 T-61 (depends T-52,T-44).
//
// v0 approach: deterministic table cores over existing backend models:
//   - triage list filters Store::listDefects rows by state/checker/impact;
//     triage set updates the selected defect state and writes a deterministic
//     triage_log row in one transaction. selector accepts defect id or
//     fingerprint; the first row in Store ORDER BY id order wins duplicates.
//     triage log lists triage_log rows by defect id. expires evaluation and
//     rich triage history/JSON land later; log.at remains empty in v0.
//   - rules list/show uses CheckerRegistry metadata in registration order;
//     rules set v0 supports only --enabled=true|false. pack/load, metadata
//     mutation and JSON output land later.
//   - config show/validate uses capture::loadConfig's YAML subset. checker
//     entries are emitted in std::map order and suppressions in vector order;
//     config init and rich YAML serialization land later.
//   - list/set see one row per issue (its newest occurrence); the state is
//     stored with the issue and carried into later snapshots.
//   - All cores return spec 04 §8 exit codes: 0 success, 2 Store/registry/
//     config error, 3 usage/configuration error or unknown defect. Output is tab-separated
//     table text; no defect/rule count alone changes the exit code.

#pragma once

#include "analysis/checker.h"
#include "backend/store.h"

#include <string>
#include <vector>

namespace kagami::cli {

struct TriageOptions {
  std::string command;       ///< list | set | log
  std::string selector;      ///< defect id or fingerprint for set/log
  std::string state;         ///< new|confirmed|fp|fixed|deferred
  std::string checker;       ///< triage list checker filter
  std::string impact;        ///< triage list High|Medium|Low filter
  std::string comment;       ///< triage set comment (stored in triage_log)
  std::string expires;       ///< v0: displayed but expiry evaluation lands later
  std::string actor = "cli"; ///< v0 actor label: cli or api; empty defaults to cli
};

struct TriageResult {
  int exitCode = 0;
  std::string output;
  std::string error;
};

TriageResult triage(backend::Store& store, const TriageOptions& options);

struct RulesOptions {
  std::string command; ///< list | show | set | pack | load
  std::string id;
  std::string pack;
  std::string kind; ///< rule|defect|metric filter for rules list
  bool enabledOnly = false;
  int enabled = -1;   ///< -1 = unchanged, 0 = false, 1 = true
  std::string impact; ///< v0: only --enabled is mutable
  int integrity = 0;  ///< v0: only --enabled is mutable
};

struct RulesResult {
  int exitCode = 0;
  std::string output;
  std::string error;
};

RulesResult rules(analysis::CheckerRegistry& registry, const RulesOptions& options);

struct ConfigOptions {
  std::string command; ///< show | validate | init
  std::string path;
  std::string templateName; ///< v0: init lands later
};

struct ConfigResult {
  int exitCode = 0;
  std::string output;
  std::string error;
};

ConfigResult config(const ConfigOptions& options);

} // namespace kagami::cli
