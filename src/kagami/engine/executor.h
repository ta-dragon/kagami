// src/kagami/engine/executor.h — symbolic executor skeleton (T-12).
//
// Spec trace: docs/spec/02-architecture.md §4 (engine),
// docs/impl/0003 T-12.
//
// v0 skeleton: worklist over CFG blocks, state = symbol → SymValue
// (constant or symbolic expression). Straight-line interpretation:
//   - Var decl with initializer → evaluate + store.
//   - assignment (`=`/compound) to a DeclRef → evaluate RHS, store.
//   - constant folding for arithmetic/bitwise/shift on two constants
//     (div-by-zero / shift ≥ width → symbolic fallback).
// Branch modeling (path splitting + constraints) arrives with T-13;
// call/memory models with T-15/T-16. Budget: 1 step per statement,
// stop on exhaustion (partial result).

#pragma once

#include "analysis/budget.h"
#include "ir/ir.h"
#include "midend/cfg.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>

namespace kagami::engine {

/// A symbolic value: either a constant or an unevaluated expression
/// (rendered s-expression via midend::valueToString).
struct SymValue {
  enum class Kind { Const, Symbolic };

  Kind kind = Kind::Symbolic;
  long long constVal = 0;
  std::string expr; ///< symbolic rendering (e.g. "(a + 1)")

  bool isConst() const { return kind == Kind::Const; }
};

/// Deterministic state: ordered map symbol → value.
using SymState = std::map<std::string, SymValue>;

struct ExecResult {
  SymState finalState;
  size_t steps = 0;
  bool budgetExhausted = false;
};

/// Execute a function (Cfg + its IR Function node) under a step budget.
ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget);

} // namespace kagami::engine
