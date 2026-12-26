// src/kagami/midend/da.h — definite assignment v0 (block granularity).
//
// Spec trace: docs/spec/02-architecture.md §3.4 (definite assignment),
// docs/impl/0003 T-11. Feeds the UNINIT checkers (T-29/T-30/T-35).
//
// MUST-analysis over CFG blocks: assignedOnEntry[B] = symbols definitely
// assigned when control enters B. Params count as assigned at entry.
// Transfers inside a block: Var with initializer / plain assignment to a
// DeclRef add the symbol; joins intersect (MUST). A Use point of symbol s
// in block B with s ∉ assignedOnEntry[B] is an uninit-read candidate
// (KGM-UNINIT-* supply).
//
// v0 limitations (documented): block granularity (statement-level
// precision later); assignments nested in a block's statements are
// applied to the whole block (over-approximation → misses, no FPs);
// globals/fields not tracked yet.

#pragma once

#include "ir/ir.h"
#include "midend/cfg.h"

#include <set>
#include <string>
#include <vector>

namespace kagami::midend {

struct UninitRead {
  std::string symbol;
  const ir::Node* node = nullptr; ///< the reading node
  unsigned block = 0;             ///< block of the read
};

struct DAResult {
  /// Symbols definitely assigned on block entry (parallel to Cfg::blocks).
  std::vector<std::set<std::string>> assignedOnEntry;
  /// Read points whose symbol is not assigned on block entry.
  std::vector<UninitRead> uninitReads;
};

/// Definite assignment analysis for a function (Cfg + its IR node).
DAResult buildDefiniteAssignment(const Cfg& cfg, const ir::Node& fn);

} // namespace kagami::midend
