// src/kagami/report/sarif.cpp — Report.Sarif (T-57).

#include "report/sarif.h"

#include "core/path.h"

#include "backend/fingerprint.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace kagami::report {

namespace {

std::string jsonString(const std::string& value) {
  static const char hex[] = "0123456789abcdef";
  std::string out = "\"";
  for (unsigned char c : value) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[(c >> 4) & 0xf];
        out += hex[c & 0xf];
      } else {
        out += static_cast<char>(c);
      }
      break;
    }
  }
  out += '"';
  return out;
}

class JsonObject {
 public:
  void stringField(const std::string& key, const std::string& value) {
    rawField(key, jsonString(value));
  }
  void intField(const std::string& key, long long value) { rawField(key, std::to_string(value)); }
  void boolField(const std::string& key, bool value) { rawField(key, value ? "true" : "false"); }
  void rawField(const std::string& key, const std::string& raw) {
    if (!first_)
      out_ += ',';
    first_ = false;
    out_ += jsonString(key) + ":" + raw;
  }
  std::string finish() { return out_ + "}"; }

 private:
  std::string out_ = "{";
  bool first_ = true;
};

std::string jsonArray(const std::vector<std::string>& elements) {
  std::string out = "[";
  for (size_t i = 0; i < elements.size(); ++i) {
    if (i)
      out += ',';
    out += elements[i];
  }
  out += ']';
  return out;
}

std::string intArray(const std::vector<int>& values) {
  std::vector<std::string> encoded;
  for (int value : values)
    encoded.push_back(std::to_string(value));
  return jsonArray(encoded);
}

std::string stringArray(const std::vector<std::string>& values) {
  std::vector<std::string> encoded;
  for (const std::string& value : values)
    encoded.push_back(jsonString(value));
  return jsonArray(encoded);
}

std::string
standardsJson(const std::vector<std::pair<std::string, std::vector<std::string>>>& standards) {
  std::vector<std::string> entries;
  for (const auto& [standard, items] : standards) {
    JsonObject entry;
    entry.rawField(standard, stringArray(items));
    entries.push_back(entry.finish());
  }
  return jsonArray(entries);
}

std::string ruleId(const analysis::Defect& defect) {
  return defect.checker.id.empty() ? "KGM-UNKNOWN" : defect.checker.id;
}

std::string ruleName(const analysis::Defect& defect) {
  if (!defect.checker.name.empty())
    return defect.checker.name;
  if (!defect.checker.id.empty())
    return defect.checker.id;
  return "KAGAMI";
}

const char* levelFor(analysis::Impact impact) {
  switch (impact) {
  case analysis::Impact::High:
    return "error";
  case analysis::Impact::Medium:
    return "warning";
  case analysis::Impact::Low:
    return "note";
  }
  return "note";
}

std::string messageFor(const analysis::Defect& defect) {
  if (!defect.notes.empty()) {
    std::vector<std::string> notes = defect.notes;
    std::sort(notes.begin(), notes.end());
    std::string message;
    for (size_t i = 0; i < notes.size(); ++i) {
      if (i)
        message += "; ";
      message += notes[i];
    }
    return message;
  }
  if (!defect.function.empty())
    return defect.function + ": " + ruleName(defect);
  return ruleName(defect) + " defect";
}

std::string fingerprintFor(const analysis::Defect& defect) {
  if (!defect.fingerprint.empty())
    return defect.fingerprint;
  return backend::fingerprintOf(defect);
}

bool validLocation(const analysis::SourceLocation& loc) {
  return !loc.file.empty() && loc.line > 0;
}

std::string artifactLocationJson(const std::string& file) {
  JsonObject artifact;
  const std::string uri = core::pathToUri(file);
  artifact.stringField("uri", uri);
  if (!core::isAbsolutePath(core::normalizePath(file)))
    artifact.stringField("uriBaseId", "%SRCROOT%");
  return artifact.finish();
}

std::string physicalLocationJson(const analysis::SourceLocation& loc) {
  JsonObject physical;
  physical.rawField("artifactLocation", artifactLocationJson(loc.file));
  JsonObject region;
  region.intField("startLine", loc.line);
  region.intField("startColumn", loc.column > 0 ? loc.column : 1);
  physical.rawField("region", region.finish());
  return physical.finish();
}

std::string primaryLocationsJson(const analysis::SourceLocation& loc) {
  if (!validLocation(loc))
    return "[]";
  JsonObject location;
  location.rawField("physicalLocation", physicalLocationJson(loc));
  return jsonArray({location.finish()});
}

std::string eventText(const analysis::DefectEvent& event) {
  std::string text = std::to_string(event.seq) + ":" + event.kind + ":" + event.symbol;
  if (!event.value.empty())
    text += " value=" + event.value;
  if (!event.condition.empty())
    text += " condition=" + event.condition;
  if (event.hasTaken)
    text += event.taken ? " taken=true" : " taken=false";
  else
    text += " taken=null";
  return text;
}

std::string relatedLocationJson(const analysis::DefectEvent& event) {
  JsonObject related;
  related.rawField("physicalLocation", physicalLocationJson(event.loc));
  JsonObject message;
  message.stringField("text", eventText(event));
  related.rawField("message", message.finish());
  return related.finish();
}

std::string threadFlowLocationJson(const analysis::DefectEvent& event) {
  JsonObject location;
  location.rawField("physicalLocation", physicalLocationJson(event.loc));
  JsonObject message;
  message.stringField("text", eventText(event));
  location.rawField("message", message.finish());
  JsonObject threadLocation;
  threadLocation.rawField("location", location.finish());
  return threadLocation.finish();
}

bool eventLess(const analysis::DefectEvent& a, const analysis::DefectEvent& b) {
  return std::tie(a.seq, a.kind, a.symbol, a.value, a.condition, a.hasTaken, a.taken, a.loc.file,
                  a.loc.line, a.loc.column) < std::tie(b.seq, b.kind, b.symbol, b.value,
                                                       b.condition, b.hasTaken, b.taken, b.loc.file,
                                                       b.loc.line, b.loc.column);
}

std::pair<std::string, std::string> ruleJson(const analysis::Defect& defect) {
  JsonObject rule;
  rule.stringField("id", ruleId(defect));
  rule.stringField("name", ruleName(defect));
  JsonObject description;
  description.stringField("text", ruleName(defect));
  rule.rawField("shortDescription", description.finish());

  JsonObject properties;
  properties.rawField("cwe", intArray(defect.taxonomy.cwe));
  properties.intField("integrity", defect.integrity);
  properties.stringField("impact", analysis::impactToString(defect.impact));
  properties.rawField("standards", standardsJson(defect.taxonomy.standards));
  properties.stringField("pack", "");
  properties.stringField("kind", "defect");
  properties.boolField("fixable", false);
  rule.rawField("properties", properties.finish());
  return {ruleId(defect), rule.finish()};
}

std::string resultJson(const analysis::Defect& defect) {
  std::vector<analysis::DefectEvent> events = defect.events;
  std::sort(events.begin(), events.end(), eventLess);
  std::vector<std::string> related;
  std::vector<std::string> flowLocations;
  for (const analysis::DefectEvent& event : events) {
    if (!validLocation(event.loc))
      continue;
    related.push_back(relatedLocationJson(event));
    flowLocations.push_back(threadFlowLocationJson(event));
  }

  JsonObject result;
  result.stringField("ruleId", ruleId(defect));
  result.stringField("level", levelFor(defect.impact));
  JsonObject message;
  message.stringField("text", messageFor(defect));
  result.rawField("message", message.finish());
  result.rawField("locations", primaryLocationsJson(defect.location));
  result.rawField("relatedLocations", jsonArray(related));

  if (flowLocations.empty()) {
    result.rawField("codeFlows", "[]");
  } else {
    JsonObject threadFlow;
    threadFlow.rawField("locations", jsonArray(flowLocations));
    JsonObject codeFlow;
    codeFlow.rawField("threadFlows", jsonArray({threadFlow.finish()}));
    result.rawField("codeFlows", jsonArray({codeFlow.finish()}));
  }

  JsonObject partial;
  partial.stringField("kagami/v2", fingerprintFor(defect));
  result.rawField("partialFingerprints", partial.finish());
  result.rawField("suppressions", "[]");

  JsonObject properties;
  properties.stringField("state", analysis::stateToString(defect.state));
  result.rawField("properties", properties.finish());
  result.rawField("fixes", "[]");
  return result.finish();
}

/// One invocation reporting every TU that could not be fully parsed.
std::string invocationJson(const std::vector<core::TuRecord>& tus) {
  std::vector<std::string> notifications;
  for (const core::TuRecord& tu : tus) {
    std::string text = tu.file + ": " + core::tuStatusName(tu.status);
    for (const core::TuDiagnostic& d : tu.diagnostics)
      text += "\n" + core::formatDiagnostic(d);
    JsonObject message;
    message.stringField("text", text);
    JsonObject physical;
    physical.rawField("artifactLocation", artifactLocationJson(tu.file));
    JsonObject location;
    location.rawField("physicalLocation", physical.finish());
    JsonObject notification;
    notification.stringField("level", "error");
    notification.rawField("message", message.finish());
    notification.rawField("locations", jsonArray({location.finish()}));
    notifications.push_back(notification.finish());
  }
  JsonObject invocation;
  invocation.boolField("executionSuccessful", false);
  invocation.rawField("toolExecutionNotifications", jsonArray(notifications));
  return invocation.finish();
}

std::string toolJson(const SarifOptions& options, const std::map<std::string, std::string>& rules) {
  std::vector<std::string> documents;
  for (const auto& [id, document] : rules)
    documents.push_back(document);
  JsonObject driver;
  driver.stringField("name", options.toolName.empty() ? "KAGAMI" : options.toolName);
  driver.stringField("version", options.toolVersion.empty() ? "0.1.0" : options.toolVersion);
  driver.rawField("rules", jsonArray(documents));
  JsonObject tool;
  tool.rawField("driver", driver.finish());
  return tool.finish();
}

bool writeText(const std::string& path, const std::string& text, std::string& error) {
  const std::filesystem::path output = core::toFsPath(path);
  std::error_code ec;
  if (output.has_parent_path()) {
    std::filesystem::create_directories(output.parent_path(), ec);
    if (ec) {
      error = "cannot create report directory: " + ec.message();
      return false;
    }
  }
  std::ofstream out(output, std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  out << text;
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  return true;
}

} // namespace

SarifResult sarifToJson(const Report& report, const SarifOptions& options) {
  SarifResult out;
  if (!report.error.empty()) {
    out.error = report.error;
    return out;
  }

  std::map<std::string, std::string> rules;
  std::vector<std::string> results;
  for (const analysis::AnalysisResult& analysisResult : report.results) {
    for (const analysis::Defect& defect : analysisResult.defects) {
      auto rule = ruleJson(defect);
      auto [it, inserted] = rules.emplace(rule.first, rule.second);
      if (!inserted && rule.second < it->second)
        it->second = rule.second; // deterministic duplicate-rule winner
      results.push_back(resultJson(defect));
    }
  }
  std::sort(results.begin(), results.end());
  out.rules = rules.size();
  out.results = results.size();

  JsonObject run;
  run.rawField("tool", toolJson(options, rules));
  if (!options.snapshotId.empty()) {
    JsonObject automation;
    automation.stringField("id", options.snapshotId);
    run.rawField("automationDetails", automation.finish());
  }
  if (!report.incompleteTus.empty())
    run.rawField("invocations", jsonArray({invocationJson(report.incompleteTus)}));
  JsonObject rootDescription;
  rootDescription.stringField("text", "project root (analyzed directory)");
  JsonObject sourceRoot;
  sourceRoot.rawField("description", rootDescription.finish());
  JsonObject baseIds;
  baseIds.rawField("%SRCROOT%", sourceRoot.finish());
  run.rawField("originalUriBaseIds", baseIds.finish());
  run.rawField("results", jsonArray(results));

  JsonObject root;
  root.stringField("version", "2.1.0");
  root.stringField("$schema", "https://json.schemastore.org/sarif-2.1.0.json");
  root.rawField("runs", jsonArray({run.finish()}));
  out.json = root.finish();
  return out;
}

bool saveSarif(const std::string& path, const Report& report, const SarifOptions& options,
               std::string& error) {
  error.clear();
  auto sarif = sarifToJson(report, options);
  if (!sarif.error.empty()) {
    error = sarif.error;
    return false;
  }
  return writeText(path, sarif.json, error);
}

} // namespace kagami::report
