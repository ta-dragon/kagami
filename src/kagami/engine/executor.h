// src/kagami/engine/executor.h — symbolic executor (T-12/T-13).
//
// Spec trace: docs/spec/02-architecture.md §4 (engine), §4.2 (integrity),
// §7.5 (budget), docs/impl/0003 T-12/T-13.
//
// v1: per-path states. Worklist of (block, PathState); a block with
// successors forks one PathState per edge (branch modeling); a BranchFact
// records each evaluated condition and whether it was constant-known
// (drives the v0 integrity estimate). Backward edges are iteration-
// capped (maxLoopIterations); global path cap (maxPaths). Constant
// folding + symbolic propagation as in T-12. Call/memory models:
// T-15/T-16.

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
/// (rendered s-expression via midend::valueToString). Carries an
/// optional known value range (T-19).
struct SymValue {
  enum class Kind { Const, Symbolic };

  Kind kind = Kind::Symbolic;
  long long constVal = 0;
  std::string expr;                      ///< symbolic rendering (e.g. "(a + 1)")
  std::optional<midend::IntRange> range; ///< known range (T-19)
  /// C type of a constant (constVal is its bit pattern, see int_type.h).
  std::optional<midend::IntType> type;

  bool isConst() const { return kind == Kind::Const; }
};

bool operator==(const SymValue& a, const SymValue& b);

/// Deterministic state: ordered map symbol → value.
using SymState = std::map<std::string, SymValue>;

/// Join two states (T-14): per symbol, equal values keep, differing
/// values become a symbolic top "(a | b)". Symbols present on only one
/// side are kept.
SymState joinStates(const SymState& a, const SymState& b);

/// One evaluated branch condition on a path.
struct BranchFact {
  std::string cond;        ///< condition text (edge cond)
  unsigned block = 0;      ///< block holding the condition
  bool constKnown = false; ///< condition evaluated to a constant
};

/// Per-path execution state.
struct PathState {
  SymState vars;
  std::vector<BranchFact> branches;        ///< conditions evaluated
  std::map<unsigned, unsigned> loopCounts; ///< loop header → iterations
};

struct ExecutorOptions {
  size_t maxPaths = 64;           ///< global path/worklist cap
  unsigned maxLoopIterations = 8; ///< per-loop back-edge cap
  unsigned maxRejoins = 4;        ///< per-block join re-executions (T-14)

  /// Interprocedural v0 (T-17): callee name → its IR Function node
  /// (built by the caller from the TU). Single-level: calls nested
  /// inside a summary evaluation stay symbolic (cycle-safe).
  const std::map<std::string, const ir::Node*>* interproc = nullptr;
};

/// A heap object (T-16 v0): field store/load + freed flag. malloc
/// returns a symbolic "heapN" token; pointers to it are those tokens.
struct HeapObject {
  std::map<std::string, SymValue> fields; ///< field name → value
  bool freed = false;                     ///< free() observed
};

/// Heap model snapshot (T-16): token → object. Executor-global in v0
/// (shared across paths; path-precise memory is a later refinement).
using HeapModel = std::map<std::string, HeapObject>;

struct ExecResult {
  std::vector<PathState> paths; ///< final states (blocks without succs)
  SymState finalState;          ///< last path's vars (T-12 compatibility)
  HeapModel heap;               ///< heap snapshot (T-16)
  size_t steps = 0;
  size_t pathsExplored = 0;
  bool budgetExhausted = false;
  bool truncated = false; ///< path or loop cap hit
  bool merged = false;    ///< a join changed a state (T-14)
  int integrity = 4;      ///< spec 02 §4.2 (v0 heuristic, see .cpp)
};

/// Execute a function (Cfg + its IR Function node) under a step budget.
ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget, const ExecutorOptions& options = {});

} // namespace kagami::engine
