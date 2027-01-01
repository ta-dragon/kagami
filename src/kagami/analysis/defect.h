// src/kagami/analysis/defect.h — Defect / AnalysisResult data model.
//
// Spec trace: docs/spec/04-interfaces.md §4 (Defect data model),
// docs/spec/02-architecture.md §2 (analysis results),
// docs/impl/0003 T-01.
//
// Pure data: no engine dependencies. JSON output (defectToJson /
// resultToJson) follows spec 04 §4 field order verbatim so reports and the
// DB store agree; both are deterministic (fixed key order, vector-order
// preservation, no hash iteration).

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kagami::analysis {

/// Severity axis (spec 03 §1: High/Medium/Low).
enum class Impact { High, Medium, Low };

/// Triage state (spec 04 §1.9: new|confirmed|fp|fixed|deferred).
enum class DefectState { New, Confirmed, Fp, Fixed, Deferred };

struct SourceLocation {
  std::string file;
  int line = 0;
  int column = 0;
};

/// One step of the path trace (spec 04 §4 "events").
/// `hasTaken` distinguishes "branch without edge info" from "taken=false".
struct DefectEvent {
  int seq = 0;
  std::string kind;      ///< "assign" | "branch" | "deref" | ...
  std::string symbol;    ///< symbol name (may be a dotted path)
  std::string value;     ///< assign: value text (empty if unknown)
  std::string condition; ///< branch: condition text
  bool hasTaken = false; ///< branch: edge info present
  bool taken = false;    ///< branch: which edge was followed
  SourceLocation loc;
};

/// Checker identity as recorded on a defect (full metadata lives in the
/// registry, T-02; the defect carries only the stable pair).
struct CheckerRef {
  std::string id;   ///< "KGM-NUL-001"
  std::string name; ///< "FORWARD_NULL"
};

/// CWE / standards mapping (spec 03 §1 taxonomy). `standards` is an ordered
/// vector of pairs, NOT a map, so JSON key order is deterministic.
struct Taxonomy {
  std::vector<int> cwe;
  std::vector<std::pair<std::string, std::vector<std::string>>> standards;
};

struct Defect {
  std::string id;          ///< short run-local id, "df-xxxxxx"
  std::string fingerprint; ///< stable cross-run identity (computed T-50)
  CheckerRef checker;
  Taxonomy taxonomy;
  int integrity = 1; ///< 1..4 (spec 02 §4.2)
  Impact impact = Impact::Medium;
  DefectState state = DefectState::New;
  std::string firstSnapshot; ///< store-owned; empty until snapshotting
  std::string lastSnapshot;
  int occurrenceCount = 1;
  SourceLocation location;         ///< primary location of the defect
  std::string function;            ///< enclosing function name
  std::vector<DefectEvent> events; ///< ordered path trace
  std::vector<std::string> notes;  ///< human-readable annotations

  // Fingerprint inputs (spec 02 §6.2). Not part of the spec 04 §4 JSON.
  // The driver fills them after the checkers ran. A checker that sets
  // sinkAnchor itself also owns `events`: they are taken as the exact causal
  // trace and the driver does not prune them.
  std::string definitionFile;    ///< project-relative file of the function definition, '/'
  std::string functionSignature; ///< qualified name + parameter types
  std::string sinkAnchor;        ///< normalized sink operation, expression and variable
  /// TUs that reported this same header defect (T-81); empty for one TU.
  std::vector<std::string> occurrenceTus;
  /// T-89: found in a function another unit defines, from a call in this one.
  /// Not serialized.
  bool imported = false;
};

std::string impactToString(Impact i);
DefectState stringToState(const std::string& s);
std::string stateToString(DefectState s);

/// Serialize one defect (spec 04 §4 field order; 2-space indent).
std::string defectToJson(const Defect& d);

/// Order by that text, which is computed once per defect: a long trace makes
/// it big.
void sortByJson(std::vector<Defect>& defects);

/// Per-function analysis output (what an engine run yields for one function).
struct AnalysisResult {
  std::string function;
  std::string file;
  std::vector<Defect> defects;
  bool truncated = false; ///< a path or step limit cut the exploration short
  bool imported = false;  ///< T-89: a row for another unit's function
};

/// Serialize an AnalysisResult (function/file header + defects array).
std::string resultToJson(const AnalysisResult& r);

} // namespace kagami::analysis
