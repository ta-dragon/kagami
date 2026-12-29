// src/kagami/engine/executor.h — variable-level view of one engine run.
//
// Spec trace: docs/spec/02-architecture.md §4 (engine), §4.2 (integrity),
// §7.5 (budget), docs/impl/0003 T-12..T-19, T-79.
//
// The exploration itself is engine/path_engine; this renders the variables of
// the states that left the function.

#pragma once

#include "analysis/budget.h"
#include "ir/ir.h"
#include "midend/cfg.h"
#include "midend/int_type.h"
#include "midend/range.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kagami::engine {

/// A symbolic value: either a constant or an unevaluated expression
/// (s-expression). Carries an optional known value range (T-19).
struct SymValue {
  enum class Kind { Const, Symbolic };

  Kind kind = Kind::Symbolic;
  long long constVal = 0;
  std::string expr;                      ///< rendering (e.g. "(a + 1)")
  std::optional<midend::IntRange> range; ///< known range (T-19)
  /// C type of a constant (constVal is its bit pattern, see int_type.h).
  std::optional<midend::IntType> type;

  bool isConst() const { return kind == Kind::Const; }
};

bool operator==(const SymValue& a, const SymValue& b);

/// Deterministic state: ordered map variable → value.
using SymState = std::map<std::string, SymValue>;

/// Variables at one way out of the function. "return" holds the returned value.
struct PathState {
  SymState vars;
};

struct ExecutorOptions {
  size_t maxPaths = 64; ///< distinct states per block

  /// Interprocedural v0 (T-17): callee name → its IR Function node
  /// (built by the caller from the TU). Calls are followed one level.
  const std::map<std::string, const ir::Node*>* interproc = nullptr;
};

/// A heap object (T-16): field values + freed flag. Pointers to it render as
/// "heapN", numbered by allocation site.
struct HeapObject {
  std::map<std::string, SymValue> fields; ///< field name → value
  bool freed = false;                     ///< free() observed
};

using HeapModel = std::map<std::string, HeapObject>;

struct ExecResult {
  std::vector<PathState> paths; ///< distinct states that left the function
  SymState finalState;          ///< last path's vars
  HeapModel heap;               ///< objects of those states
  size_t steps = 0;
  size_t pathsExplored = 0;
  bool budgetExhausted = false;
  bool truncated = false; ///< a limit cut the exploration short
  /// Spec 02 §4.2: 4 no unknown branch, 3 forked on one, 2 truncated, 1 budget.
  int integrity = 4;
};

/// Execute a function (Cfg + its IR Function node) under a step budget.
ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget, const ExecutorOptions& options = {});

} // namespace kagami::engine
