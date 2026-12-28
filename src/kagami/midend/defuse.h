// src/kagami/midend/defuse.h — def-use chains v0 (function scope).
//
// Spec trace: docs/spec/02-architecture.md §3.4 (def-use),
// docs/impl/0003 T-08.
//
// v0: pre-order walk of the function body (source order ≈ CFG order;
// true CFG order arrives with T-09/T-10). Assignment semantics:
//   - Var declaration with initializer → Def(symbol), initializer walked
//     for Uses.
//   - plain `=` → LHS DeclRef is Def, operands walked for Uses.
//   - compound assignment (`+=` etc.) → LHS is Def AND Use (it is read),
//     RHS walked for Uses.
//   - DeclRef → Use.
// Params/global references appear as Uses without a matching Def.

#pragma once

#include "ir/ir.h"

#include <string>
#include <string_view>
#include <vector>

namespace kagami::midend {

enum class DefUseKind { Def, Use };

struct DefUsePoint {
  DefUseKind kind = DefUseKind::Use;
  std::string symbol;
  const ir::Node* node = nullptr; ///< assigning / reading node
  int declId = -1;                ///< identity of the symbol (ir::Node::declId)
};

std::string kindName(DefUseKind k);

/// All def-use points of a function, in walk order. Non-Function input
/// (or a body-less prototype) → empty.
std::vector<DefUsePoint> buildDefUse(const ir::Node& fn);

/// Def-use points for one symbol, in walk order (filtered view).
std::vector<DefUsePoint> defUseChain(const ir::Node& fn, std::string_view symbol);

} // namespace kagami::midend
