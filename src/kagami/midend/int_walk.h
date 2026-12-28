// src/kagami/midend/int_walk.h — shared statement-order range walk of the
// integer checkers (review R13).
//
// One pass in source order. A value is known only when the walk can justify
// it: branches are joined, anything a loop modifies is unknown inside and
// after it, and labels, `&x` and calls (for non-locals) drop knowledge.

#pragma once

#include "ir/ir.h"
#include "midend/int_type.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

namespace kagami::midend {

/// Variable → known value; absent or nullopt = unknown.
using IntEnv = std::map<std::string, std::optional<TypedRange>>;

/// Evaluate an expression in env (no side effects). For operator nodes,
/// `overflow` describes that operator alone.
RangeResult evalInt(const ir::Node& expr, const IntEnv& env);

/// Strip parentheses and transparent wrappers.
const ir::Node* unwrapExpr(const ir::Node* n);

bool isAssignOpSpelling(const std::string& op);

struct IntWalkState {
  IntEnv env;
  std::set<std::string> guarded; ///< names referenced by an enclosing if
  std::string target;            ///< assignment target being computed
};

struct IntWalkHooks {
  /// Every Binary / Unary / Cast node, after its operands, before any
  /// assignment it performs takes effect.
  std::function<void(const ir::Node&, const IntWalkState&)> onOperator;
  /// Variable initialization, assignment to a variable, and "return".
  std::function<void(const std::string& name, const ir::SourceLocation&)> onAssign;
};

void walkIntRanges(const ir::Node& fn, const IntWalkHooks& hooks);

} // namespace kagami::midend
