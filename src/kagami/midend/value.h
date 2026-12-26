// src/kagami/midend/value.h — lvalue/rvalue model (expression → Value).
//
// Spec trace: docs/spec/02-architecture.md §3.2/§3.4 (expression model),
// docs/impl/0003 T-06.
//
// v0: structural extraction of an IR expression node into a Value tree —
// literal / symbol (DeclRef) / op (Binary/Unary) / index (ArraySubscript)
// / member (MemberRef) / cast. ParenExpr is transparent (unwrapped).
// Calls and richer semantics arrive with the engine (T-12/T-15).

#pragma once

#include "ir/ir.h"

#include <string>
#include <vector>

namespace kagami::midend {

struct Value {
  enum class Kind { Literal, Symbol, Op, Index, Member, Cast, Call, Unknown };

  Kind kind = Kind::Unknown;
  std::string text;               ///< Literal / Symbol / Member name / callee
  const ir::Type* type = nullptr; ///< Result type (IR-owned)
  std::vector<Value> ops;         ///< Operands: Op 1–2, Index 2, Member 1, Cast 1, Call args
  int refTarget = -1;             ///< Symbol: DeclRef target node id (-1 unknown)
};

std::string kindName(Value::Kind k);

/// S-expression rendering for tests/debugging:
/// `42`, `a`, `(a + b)`, `(- a)`, `(p[i])`, `(s->x)`, `((double) a)`, `?`.
std::string valueToString(const Value& v);

/// Extract the Value structure of an expression node (ParenExpr-aware).
/// Non-expression / empty input → Unknown.
Value extractValue(const ir::Node& e);

} // namespace kagami::midend
