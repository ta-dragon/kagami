// src/kagami/analysis/checker.h — Checker interface v0 + registry.
//
// Spec trace: docs/spec/03-checkers.md §1 (checker metadata schema),
// docs/spec/02-architecture.md §2 (analyzers),
// docs/impl/0003 T-02.
//
// v0 scope: metadata (id/name/kind/category/engine/integrity/impact/
// defaultEnabled), registration with stable order, id lookup, enable filter.
// The per-function driver that invokes checkers lands in T-03; checkers
// are plain virtual classes owned by the registry. T-67 adds an optional
// whole-TU analyzeTranslationUnit hook; its default empty result preserves
// the existing per-function behavior.

#pragma once

#include "analysis/budget.h"
#include "analysis/defect.h"
#include "ir/ir.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace kagami::engine {
class Hooks;
}

namespace kagami::analysis {

/// Checker kind (spec 03 §1: defect / rule / metric).
enum class CheckerKind { Defect, Rule, Metric };

/// Engine that backs the checker (spec 03 §1).
enum class EngineKind { Symbolic, Dataflow, Taint, Lint, Concurrency, Metric };

std::string kindToString(CheckerKind k);
std::string engineToString(EngineKind e);

/// Checker metadata (spec 03 §1 subset for Phase 1 v0).
struct CheckerMeta {
  std::string id;   ///< stable id, "KGM-NUL-001"
  std::string name; ///< display name, "FORWARD_NULL"
  CheckerKind kind = CheckerKind::Defect;
  std::string category; ///< "null" | "mem" | "int" | ...
  EngineKind engine = EngineKind::Symbolic;
  int integrity = 2; ///< default integrity (spec 02 §4.2)
  Impact impact = Impact::Medium;
  bool defaultEnabled = true;
};

/// A checker visits functions (driver: T-03) and returns defects.
class Checker {
 public:
  virtual ~Checker() = default;

  virtual const CheckerMeta& meta() const = 0;

  /// Analyze one function (IR function node) under a shared step budget
  /// (T-04). Implementations must not retain the references past the call
  /// (TU lifetime is the caller's).
  virtual std::vector<Defect> analyzeFunction(const ir::Node& fn, AnalysisBudget& budget) = 0;

  /// Hooks into the path engine, or null. The driver explores each function
  /// once for all of them and does not call their analyzeFunction.
  virtual kagami::engine::Hooks* pathHooks() { return nullptr; }

  /// Whole-TU hook for reachability/lint passes. The default is empty so all
  /// existing per-function checkers retain the T-03 driver behavior. A TU
  /// hook returns AnalysisResult rows; the driver merges them into the matching
  /// per-function result (or appends a TU-only result when budget stopped early).
  virtual std::vector<AnalysisResult> analyzeTranslationUnit(const ir::TranslationUnit&,
                                                             AnalysisBudget&) {
    return {};
  }
};

/// Registry: owns checkers, stable registration order, id index,
/// enable/disable (defaultEnabled initial, setEnabled override).
class CheckerRegistry {
 public:
  /// Take ownership. Returns false on empty id or duplicate id.
  bool add(std::unique_ptr<Checker> checker);

  /// Lookup by id; nullptr when unknown.
  const Checker* findById(const std::string& id) const;

  /// All checkers in registration order (deterministic).
  const std::vector<Checker*>& all() const { return view_; }

  /// Enabled checkers, same relative order.
  std::vector<Checker*> enabled() const;

  /// Override the enabled flag (spec 04 §1.10 rules). False when unknown.
  bool setEnabled(const std::string& id, bool on);

  size_t size() const { return owned_.size(); }

 private:
  std::vector<std::unique_ptr<Checker>> owned_;
  std::vector<Checker*> view_;                    ///< mirrors owned_ (stable non-owning order)
  std::vector<bool> enabled_;                     ///< parallel to view_
  std::unordered_map<std::string, size_t> index_; ///< id -> position
};

} // namespace kagami::analysis
