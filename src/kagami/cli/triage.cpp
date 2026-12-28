// src/kagami/cli/triage.cpp — triage / rules / config CLI (T-61).

#include "cli/triage.h"

#include "capture/config.h"

#include <algorithm>
#include <utility>

namespace kagami::cli {

namespace {

bool validState(const std::string& state) {
  return state == "new" || state == "confirmed" || state == "fp" || state == "fixed" ||
         state == "deferred";
}

bool validImpact(const std::string& impact) {
  return impact == "High" || impact == "Medium" || impact == "Low";
}

std::string sqlLiteral(const std::string& value) {
  std::string out = "'";
  for (char c : value) {
    if (c == '\'')
      out += "''";
    else
      out += c;
  }
  out += "'";
  return out;
}

std::string ruleTable(const analysis::CheckerMeta& meta, bool enabled) {
  return meta.id + "\t" + meta.name + "\t" + analysis::kindToString(meta.kind) + "\t" +
         meta.category + "\t" + std::to_string(meta.integrity) + "\t" +
         analysis::impactToString(meta.impact) + "\t" + (enabled ? "on" : "off") + "\n";
}

std::string configTable(const kagami::capture::Config& cfg) {
  std::string out = "checkLevel: " + std::to_string(cfg.checkLevel) + "\n";
  out += "checkerEnabled: " + std::to_string(cfg.checkerEnabled.size()) + "\n";
  for (const auto& [id, enabled] : cfg.checkerEnabled)
    out += "checker\t" + id + "\t" + (enabled ? "on" : "off") + "\n";
  out += "suppressions: " + std::to_string(cfg.suppressions.size()) + "\n";
  for (const auto& suppression : cfg.suppressions)
    out += "suppression\t" + suppression.file + "\t" + std::to_string(suppression.line) + "\t" +
           suppression.checker + "\n";
  return out;
}

bool updateTriage(backend::Store& store, const backend::DefectRecord& row,
                  const TriageOptions& options, std::string& error) {
  store.error.clear();
  if (!store.execute("BEGIN IMMEDIATE")) {
    error = store.error;
    return false;
  }
  auto rollback = [&store]() {
    const std::string saved = store.error;
    store.execute("ROLLBACK");
    store.error = saved;
  };

  // The state belongs to the issue (fingerprint), so it reaches later snapshots.
  bool updated = false;
  if (!row.fingerprint.empty()) {
    updated = store.setIssueState(row.fingerprint, options.state);
  } else if (!row.id.empty()) {
    const std::string update =
        "UPDATE defect SET state=" + sqlLiteral(options.state) + " WHERE id=" + sqlLiteral(row.id);
    updated = store.execute(update.c_str());
  } else {
    error = "defect has no stable id";
    rollback();
    return false;
  }
  if (!updated) {
    error = store.error;
    rollback();
    return false;
  }

  backend::TriageRecord log;
  log.id = "triage-" + (row.id.empty() ? row.fingerprint : row.id) + "-" + options.state;
  log.defectId = row.id.empty() ? row.fingerprint : row.id;
  log.fromState = row.state;
  log.toState = options.state;
  log.actor = options.actor.empty() ? "cli" : options.actor;
  log.comment = options.comment;
  if (!options.expires.empty()) {
    if (!log.comment.empty())
      log.comment += " ";
    log.comment += "expires=" + options.expires + " (not evaluated)";
  }
  log.at = ""; // deterministic v0: wall-clock timestamps land later
  if (!store.insertTriageLog(log)) {
    error = store.error;
    rollback();
    return false;
  }
  if (!store.execute("COMMIT")) {
    error = store.error;
    rollback();
    return false;
  }
  store.error.clear();
  return true;
}

} // namespace

TriageResult triage(backend::Store& store, const TriageOptions& options) {
  TriageResult out;
  if (options.command == "list") {
    if (!options.state.empty() && !validState(options.state)) {
      out.exitCode = 3;
      out.error = "unknown state: " + options.state;
      return out;
    }
    if (!options.impact.empty() && !validImpact(options.impact)) {
      out.exitCode = 3;
      out.error = "unknown impact: " + options.impact;
      return out;
    }
    store.error.clear();
    auto rows = store.latestOccurrences(store.listDefects());
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    std::vector<backend::DefectRecord> filtered;
    for (const backend::DefectRecord& row : rows) {
      if (!options.state.empty() && row.state != options.state)
        continue;
      if (!options.checker.empty() && row.checkerId != options.checker)
        continue;
      if (!options.impact.empty() && row.impact != options.impact)
        continue;
      filtered.push_back(row);
    }
    out.output = "defects: " + std::to_string(filtered.size()) + "\n";
    for (const backend::DefectRecord& row : filtered)
      out.output += row.id + "\t" + row.fingerprint + "\t" + row.checkerId + "\t" + row.impact +
                    "\t" + row.state + "\n";
    return out;
  }

  if (options.command == "set") {
    if (options.selector.empty() || options.state.empty()) {
      out.exitCode = 3;
      out.error = "defect id/fingerprint and --state required";
      return out;
    }
    if (!validState(options.state)) {
      out.exitCode = 3;
      out.error = "unknown state: " + options.state;
      return out;
    }
    store.error.clear();
    auto rows = store.latestOccurrences(store.listDefects());
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    const backend::DefectRecord* found = nullptr;
    for (const backend::DefectRecord& row : rows) {
      if (row.id == options.selector || row.fingerprint == options.selector) {
        found = &row;
        break;
      }
    }
    if (!found) {
      out.exitCode = 3;
      out.error = "defect not found: " + options.selector;
      return out;
    }
    std::string updateError;
    if (!updateTriage(store, *found, options, updateError)) {
      out.exitCode = 2;
      out.error = updateError;
      return out;
    }
    out.output = "triage " + options.selector + ": " + found->state + " -> " + options.state + "\n";
    if (!options.expires.empty())
      out.output += "expires: " + options.expires + " (not evaluated)\n";
    return out;
  }

  if (options.command == "log") {
    if (options.selector.empty()) {
      out.exitCode = 3;
      out.error = "defect id required";
      return out;
    }
    store.error.clear();
    auto logs = store.listTriageLogs();
    if (!store.error.empty()) {
      out.exitCode = 2;
      out.error = store.error;
      return out;
    }
    std::vector<backend::TriageRecord> matched;
    for (const backend::TriageRecord& log : logs) {
      if (log.defectId == options.selector || log.id == options.selector)
        matched.push_back(log);
    }
    if (matched.empty()) {
      const auto rows = store.listDefects();
      if (!store.error.empty()) {
        out.exitCode = 2;
        out.error = store.error;
        return out;
      }
      if (std::none_of(rows.begin(), rows.end(), [&](const auto& row) {
            return row.id == options.selector || row.fingerprint == options.selector;
          })) {
        out.exitCode = 3;
        out.error = "defect not found: " + options.selector;
        return out;
      }
    }
    out.output = "triage logs: " + std::to_string(matched.size()) + "\n";
    for (const backend::TriageRecord& log : matched)
      out.output += log.id + "\t" + log.defectId + "\t" + log.fromState + "\t" + log.toState +
                    "\t" + log.actor + "\t" + log.comment + "\t" + log.at + "\n";
    return out;
  }

  out.exitCode = 3;
  out.error = "unknown triage command: " + options.command;
  return out;
}

RulesResult rules(analysis::CheckerRegistry& registry, const RulesOptions& options) {
  RulesResult out;
  if (options.command == "list") {
    if (!options.pack.empty()) {
      out.exitCode = 3;
      out.error = "pack filter lands later";
      return out;
    }
    if (!options.kind.empty() && options.kind != "rule" && options.kind != "defect" &&
        options.kind != "metric") {
      out.exitCode = 3;
      out.error = "unknown kind: " + options.kind;
      return out;
    }
    auto enabled = registry.enabled();
    auto isEnabled = [&](analysis::Checker* checker) {
      return std::find(enabled.begin(), enabled.end(), checker) != enabled.end();
    };
    std::string rows;
    size_t count = 0;
    for (analysis::Checker* checker : registry.all()) {
      const analysis::CheckerMeta& meta = checker->meta();
      if (!options.kind.empty() && options.kind != analysis::kindToString(meta.kind))
        continue;
      const bool on = isEnabled(checker);
      if (options.enabledOnly && !on)
        continue;
      rows += ruleTable(meta, on);
      ++count;
    }
    out.output = "rules: " + std::to_string(count) + "\n" + rows;
    return out;
  }

  if (options.command == "show") {
    if (options.id.empty()) {
      out.exitCode = 3;
      out.error = "rule id required";
      return out;
    }
    const analysis::Checker* checker = registry.findById(options.id);
    if (!checker) {
      for (analysis::Checker* candidate : registry.all()) {
        if (candidate->meta().name == options.id || candidate->meta().id == options.id) {
          checker = candidate;
          break;
        }
      }
    }
    if (!checker) {
      out.exitCode = 2;
      out.error = "rule not found: " + options.id;
      return out;
    }
    auto enabled = registry.enabled();
    const bool on = std::find(enabled.begin(), enabled.end(), checker) != enabled.end();
    out.output = ruleTable(checker->meta(), on);
    return out;
  }

  if (options.command == "set") {
    if (options.id.empty()) {
      out.exitCode = 3;
      out.error = "rule id required";
      return out;
    }
    if (options.enabled != 0 && options.enabled != 1) {
      out.exitCode = 3;
      out.error = "only --enabled=true|false is supported in v0";
      return out;
    }
    if (!options.impact.empty() || options.integrity != 0) {
      out.exitCode = 3;
      out.error = "only --enabled=true|false is supported in v0";
      return out;
    }
    if (!registry.setEnabled(options.id, options.enabled == 1)) {
      out.exitCode = 2;
      out.error = "unknown checker: " + options.id;
      return out;
    }
    out.output =
        "rules " + options.id + " enabled=" + (options.enabled == 1 ? "true" : "false") + "\n";
    return out;
  }

  if (options.command == "pack" || options.command == "load") {
    out.exitCode = 3;
    out.error = "pack/load commands land later";
    return out;
  }

  out.exitCode = 3;
  out.error = "unknown rules command: " + options.command;
  return out;
}

ConfigResult config(const ConfigOptions& options) {
  ConfigResult out;
  if (options.command == "init") {
    out.exitCode = 3;
    out.error = "config init lands later";
    return out;
  }
  if (options.path.empty()) {
    out.exitCode = 3;
    out.error = "config path required";
    return out;
  }
  if (options.command != "show" && options.command != "validate") {
    out.exitCode = 3;
    out.error = "unknown config command: " + options.command;
    return out;
  }

  auto cfg = kagami::capture::loadConfig(options.path);
  if (!cfg.error.empty()) {
    out.exitCode = 2;
    out.error = cfg.error;
    return out;
  }
  if (options.command == "validate") {
    out.output = "config ok\n";
    return out;
  }
  out.output = configTable(cfg);
  return out;
}

} // namespace kagami::cli
