// src/kagami/midend/ssa.h — SSA v0: phi placement + dominators + loops.
//
// Spec trace: docs/spec/02-architecture.md §3.4 (SSA/dataflow),
// docs/impl/0003 T-10.
//
// v0 scope (block-granular, documented limitations):
//   - Dominator tree: naive fixed point (O(n²) bits, fine for function
//     CFGs), immediate dominator per block.
//   - Phi placement: per symbol, reaching-def fixed point over blocks.
//     A block X gets phi_s when X has ≥2 preds and ≥2 distinct def
//     blocks of s reach X's entry. Def granularity is per (symbol,
//     block) — several defs of one symbol in one block collapse.
//     Params count as defs in the entry block (loop-carried phis work).
//   - Natural loops: back edges (B→H with H dominating B); headers
//     collected (bodies not yet computed).

#pragma once

#include "ir/ir.h"
#include "midend/cfg.h"

#include <string>
#include <vector>

namespace kagami::midend {

struct SsaPhi {
  unsigned block = 0;
  std::string symbol;
};

struct SsaResult {
  std::vector<std::vector<SsaPhi>> phis; ///< per block, symbol-sorted
  std::vector<int> idom;                 ///< immediate dominator, -1 = none
  std::vector<unsigned> loopHeaders;     ///< ascending block ids
};

/// Build SSA facts for a function (Cfg + its IR Function node; params and
/// def-use points are derived internally).
SsaResult buildSsa(const Cfg& cfg, const ir::Node& fn);

} // namespace kagami::midend
