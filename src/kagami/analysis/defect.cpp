// src/kagami/analysis/defect.cpp — Defect model + JSON serialization.
//
// Spec trace: docs/spec/04-interfaces.md §4; impl 0003 T-01.

#include "analysis/defect.h"

#include <algorithm>

namespace kagami::analysis {

std::string impactToString(Impact i) {
  switch (i) {
  case Impact::High:
    return "High";
  case Impact::Low:
    return "Low";
  case Impact::Medium:
    break;
  }
  return "Medium";
}

DefectState stringToState(const std::string& s) {
  if (s == "confirmed")
    return DefectState::Confirmed;
  if (s == "fp")
    return DefectState::Fp;
  if (s == "fixed")
    return DefectState::Fixed;
  if (s == "deferred")
    return DefectState::Deferred;
  return DefectState::New; // includes unknown/empty
}

std::string stateToString(DefectState s) {
  switch (s) {
  case DefectState::Confirmed:
    return "confirmed";
  case DefectState::Fp:
    return "fp";
  case DefectState::Fixed:
    return "fixed";
  case DefectState::Deferred:
    return "deferred";
  case DefectState::New:
    break;
  }
  return "new";
}

// ---------------------------------------------------------------------------
// JSON (deterministic: fixed key order, vector order preserved)
// ---------------------------------------------------------------------------

namespace {

void jsonEscape(const std::string& s, std::string& out) {
  out += '"';
  for (char c : s) {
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
      if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
        out += buf;
      } else {
        out += c;
      }
    }
  }
  out += '"';
}

void jsonKey(std::string& out, const std::string& key) {
  out += "  ";
  jsonEscape(key, out);
  out += ": ";
}

void jsonLocation(const SourceLocation& l, std::string& out) {
  out += "{\n";
  jsonKey(out, "file");
  jsonEscape(l.file, out);
  out += ",\n  ";
  jsonKey(out, "line");
  out += std::to_string(l.line);
  out += ",\n  ";
  jsonKey(out, "column");
  out += std::to_string(l.column);
  out += " }";
}

} // namespace

void sortByJson(std::vector<Defect>& defects) {
  if (defects.size() < 2)
    return;
  std::vector<std::pair<std::string, size_t>> keys;
  keys.reserve(defects.size());
  for (size_t i = 0; i < defects.size(); ++i)
    keys.emplace_back(defectToJson(defects[i]), i);
  std::sort(keys.begin(), keys.end()); // the index keeps equal ones in order
  std::vector<Defect> sorted;
  sorted.reserve(defects.size());
  for (const auto& [text, i] : keys)
    sorted.push_back(std::move(defects[i]));
  defects = std::move(sorted);
}

std::string defectToJson(const Defect& d) {
  std::string out;
  out += "{\n";
  jsonKey(out, "id");
  jsonEscape(d.id, out);
  out += ",\n";
  jsonKey(out, "fingerprint");
  jsonEscape(d.fingerprint, out);
  out += ",\n";

  jsonKey(out, "checker");
  out += "{ ";
  jsonEscape("id", out);
  out += ": ";
  jsonEscape(d.checker.id, out);
  out += ", ";
  jsonEscape("name", out);
  out += ": ";
  jsonEscape(d.checker.name, out);
  out += " },\n";

  jsonKey(out, "taxonomy");
  out += "{\n    ";
  jsonKey(out, "cwe");
  out += "[";
  for (size_t i = 0; i < d.taxonomy.cwe.size(); ++i) {
    if (i)
      out += ", ";
    out += std::to_string(d.taxonomy.cwe[i]);
  }
  out += "],\n    ";
  jsonKey(out, "standards");
  out += "[";
  for (size_t i = 0; i < d.taxonomy.standards.size(); ++i) {
    const auto& [stdName, items] = d.taxonomy.standards[i];
    if (i)
      out += ", ";
    out += "{ ";
    jsonEscape(stdName, out);
    out += ": [";
    for (size_t k = 0; k < items.size(); ++k) {
      if (k)
        out += ", ";
      jsonEscape(items[k], out);
    }
    out += "] }";
  }
  out += "]\n  },\n";

  jsonKey(out, "integrity");
  out += std::to_string(d.integrity);
  out += ",\n";
  jsonKey(out, "impact");
  jsonEscape(impactToString(d.impact), out);
  out += ",\n";
  jsonKey(out, "state");
  jsonEscape(stateToString(d.state), out);
  out += ",\n";
  jsonKey(out, "firstSnapshot");
  jsonEscape(d.firstSnapshot, out);
  out += ",\n";
  jsonKey(out, "lastSnapshot");
  jsonEscape(d.lastSnapshot, out);
  out += ",\n";
  jsonKey(out, "occurrenceCount");
  out += std::to_string(d.occurrenceCount);
  out += ",\n";

  jsonKey(out, "location");
  jsonLocation(d.location, out);
  out += ",\n";
  jsonKey(out, "function");
  jsonEscape(d.function, out);
  out += ",\n";

  jsonKey(out, "events");
  if (d.events.empty()) {
    out += "[]";
  } else {
    out += "[\n";
    for (size_t i = 0; i < d.events.size(); ++i) {
      const DefectEvent& e = d.events[i];
      out += "    {\n";
      jsonKey(out, "seq");
      out += std::to_string(e.seq);
      out += ",\n    ";
      jsonKey(out, "kind");
      jsonEscape(e.kind, out);
      out += ",\n    ";
      jsonKey(out, "symbol");
      jsonEscape(e.symbol, out);
      out += ",\n    ";
      jsonKey(out, "value");
      jsonEscape(e.value, out);
      out += ",\n    ";
      jsonKey(out, "condition");
      jsonEscape(e.condition, out);
      out += ",\n    ";
      jsonKey(out, "taken");
      out += e.hasTaken ? (e.taken ? "true" : "false") : "null";
      out += ",\n    ";
      jsonKey(out, "loc");
      jsonEscape(e.loc.file + ":" + std::to_string(e.loc.line), out);
      out += "\n    }";
      if (i + 1 < d.events.size())
        out += ",";
      out += "\n";
    }
    out += "  ]";
  }
  out += ",\n";

  jsonKey(out, "notes");
  out += "[";
  for (size_t i = 0; i < d.notes.size(); ++i) {
    if (i)
      out += ", ";
    jsonEscape(d.notes[i], out);
  }
  out += "]";
  if (!d.occurrenceTus.empty()) {
    out += ",\n";
    jsonKey(out, "occurrenceTus");
    out += "[";
    for (size_t i = 0; i < d.occurrenceTus.size(); ++i) {
      if (i)
        out += ", ";
      jsonEscape(d.occurrenceTus[i], out);
    }
    out += "]";
  }
  out += "\n}";
  return out;
}

std::string resultToJson(const AnalysisResult& r) {
  std::string out;
  out += "{\n";
  jsonKey(out, "function");
  jsonEscape(r.function, out);
  out += ",\n";
  jsonKey(out, "file");
  jsonEscape(r.file, out);
  out += ",\n";
  if (r.truncated) { // only then, so that complete reports are unchanged
    jsonKey(out, "truncated");
    out += "true,\n";
  }
  jsonKey(out, "defects");
  if (r.defects.empty()) {
    out += "[]";
  } else {
    out += "[\n";
    for (size_t i = 0; i < r.defects.size(); ++i) {
      out += "  ";
      out += defectToJson(r.defects[i]);
      if (i + 1 < r.defects.size())
        out += ",";
      out += "\n";
    }
    out += "]";
  }
  out += "\n}";
  return out;
}

} // namespace kagami::analysis
