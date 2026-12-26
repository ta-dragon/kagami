// src/kagami/midend/reach.h — block reachability (T-09).
//
// Spec trace: docs/spec/02-architecture.md §3.3 (CFG), §3.4 (dataflow),
// docs/impl/0003 T-09. Feeds KGM-LOG-001 (dead code, T-33).
//
// Forward reachability from the entry block (block 0) over CFG edges.
// Blocks with no incoming edge (e.g. statements after a return) are
// unreachable. Deterministic: BFS in edge order, results in block-id
// order.

#pragma once

#include "midend/cfg.h"

#include <vector>

namespace kagami::midend {

struct ReachResult {
  std::vector<bool> reachable;       ///< per block id (parallel to Cfg::blocks)
  std::vector<unsigned> unreachable; ///< unreachable ids, ascending
};

/// Compute block reachability of a CFG. Empty CFG → empty result.
ReachResult buildReachability(const Cfg& cfg);

} // namespace kagami::midend
