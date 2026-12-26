// src/kagami/midend/ssa.cpp — SSA v0 implementation.
//
// Spec trace: 02-architecture §3.4; impl 0003 T-10.

#include "midend/ssa.h"

#include "midend/defuse.h"

#include <algorithm>
#include <queue>
#include <set>
#include <unordered_map>

namespace kagami::midend {

namespace {

// ---------------------------------------------------------------------------
// Dominators (naive fixed point over vector<bool> sets)
// ---------------------------------------------------------------------------

std::vector<std::vector<bool>> computeDoms(const Cfg& cfg,
                                           const std::vector<std::set<unsigned>>& preds) {
  const size_t n = cfg.blocks.size();
  std::vector<std::vector<bool>> dom(n, std::vector<bool>(n, false));
  if (n == 0)
    return dom;

  for (size_t i = 0; i < n; ++i) {
    for (size_t j = 0; j < n; ++j)
      dom[i][j] = true; // all blocks initially
  }
  dom[0][0] = true;
  for (size_t j = 1; j < n; ++j)
    dom[0][j] = false;

  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t i = 1; i < n; ++i) {
      std::vector<bool> next(n, true);
      if (preds[i].empty()) {
        // Unreachable: dominates only itself.
        for (size_t j = 0; j < n; ++j)
          next[j] = (j == i);
      } else {
        next.assign(n, true);
        bool first = true;
        for (unsigned p : preds[i]) {
          if (first) {
            next = dom[p];
            first = false;
          } else {
            for (size_t j = 0; j < n; ++j)
              next[j] = next[j] && dom[p][j];
          }
        }
      }
      next[i] = true;
      if (next != dom[i]) {
        dom[i] = next;
        changed = true;
      }
    }
  }
  return dom;
}

std::vector<int> computeIdom(const Cfg& cfg, const std::vector<std::vector<bool>>& dom) {
  const size_t n = cfg.blocks.size();
  std::vector<int> idom(n, -1);
  for (size_t i = 0; i < n; ++i) {
    if (i == 0)
      continue;
    // idom[i] = the unique d with dom[d] == dom[i] \ {i}
    for (size_t d = 0; d < n; ++d) {
      if (d == i)
        continue;
      if (!dom[i][d]) // d must dominate i (d ∈ dom(i))
        continue;
      bool match = true;
      for (size_t j = 0; j < n; ++j) {
        bool inI = dom[i][j] && j != i;
        if (inI != dom[d][j]) {
          match = false;
          break;
        }
      }
      if (match) {
        idom[i] = static_cast<int>(d);
        break;
      }
    }
  }
  return idom;
}

// ---------------------------------------------------------------------------
// Node → block map (subtree walk of each block's statements)
// ---------------------------------------------------------------------------

void mapSubtree(ir::Node* n, unsigned block, std::unordered_map<int, unsigned>& map) {
  if (!n)
    return;
  map[n->id] = block;
  for (ir::Node* k : n->kids)
    mapSubtree(k, block, map);
}

} // namespace

SsaResult buildSsa(const Cfg& cfg, const ir::Node& fn) {
  SsaResult out;
  const size_t n = cfg.blocks.size();
  out.phis.assign(n, {});
  out.idom.assign(n, -1);
  if (n == 0)
    return out;

  // Predecessors.
  std::vector<std::set<unsigned>> preds(n);
  for (unsigned b = 0; b < n; ++b) {
    for (const CfgEdge& e : cfg.blocks[b].succs) {
      if (e.target < n)
        preds[e.target].insert(b);
    }
  }

  // Dominators.
  auto dom = computeDoms(cfg, preds);
  out.idom = computeIdom(cfg, dom);

  // Natural loop headers: back edges B→H with H dominating B
  // (dom[b][h] = h ∈ dominators-of-b).
  {
    std::set<unsigned> headers;
    for (unsigned b = 0; b < n; ++b) {
      for (const CfgEdge& e : cfg.blocks[b].succs) {
        unsigned h = e.target;
        if (h < n && dom[b][h])
          headers.insert(h);
      }
    }
    out.loopHeaders.assign(headers.begin(), headers.end());
  }

  // Symbols: params first (defs in the entry block), then def-use symbols
  // in first-seen order.
  std::vector<std::string> symbols;
  std::unordered_map<std::string, size_t> symIndex;
  auto addSymbol = [&](const std::string& name) {
    if (name.empty() || symIndex.count(name))
      return;
    symIndex[name] = symbols.size();
    symbols.push_back(name);
  };
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar)
      addSymbol(k->name);
  }
  std::vector<DefUsePoint> du = buildDefUse(fn);
  for (const DefUsePoint& p : du)
    addSymbol(p.symbol);

  // Def blocks per symbol: DefUsePoint Defs mapped node→block, params → 0.
  std::unordered_map<int, unsigned> nodeBlock;
  for (unsigned b = 0; b < n; ++b) {
    for (ir::Node* s : cfg.blocks[b].stmts)
      mapSubtree(s, b, nodeBlock);
  }
  std::vector<std::set<unsigned>> defBlocks(symbols.size());
  for (const DefUsePoint& p : du) {
    if (p.kind != DefUseKind::Def || !p.node)
      continue;
    auto it = symIndex.find(p.symbol);
    auto blk = nodeBlock.find(p.node->id);
    if (it != symIndex.end() && blk != nodeBlock.end())
      defBlocks[it->second].insert(blk->second);
  }
  // Params: defs in the entry block.
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar) {
      auto it = symIndex.find(k->name);
      if (it != symIndex.end())
        defBlocks[it->second].insert(0);
    }
  }

  // Reaching defs per symbol (block-granular gen/kill fixed point).
  //   kill[B] = defBlocks[s] \ gen[B]  when gen[B] non-empty, else {}
  //   in[B]   = (∪ out[preds]) \ kill[B]   (entry: ∅)
  //   out[B]  = gen[B] ∪ in[B]
  // Phi_s at X  ⟺  X has ≥2 preds and |in[X]| ≥ 2.
  for (size_t s = 0; s < symbols.size(); ++s) {
    const std::set<unsigned>& defs = defBlocks[s];
    if (defs.size() < 2)
      continue; // single def block: nothing can merge
    std::vector<std::set<unsigned>> inS(n), outS(n);
    bool changed = true;
    while (changed) {
      changed = false;
      for (unsigned b = 0; b < n; ++b) {
        std::set<unsigned> gen;
        if (defs.count(b))
          gen.insert(b);
        std::set<unsigned> kill;
        if (!gen.empty()) {
          for (unsigned d : defs) {
            if (d != b)
              kill.insert(d);
          }
        }
        std::set<unsigned> unionOut;
        for (unsigned p : preds[b]) {
          for (unsigned d : outS[p])
            unionOut.insert(d);
        }
        std::set<unsigned> newIn;
        for (unsigned d : unionOut) {
          if (!kill.count(d))
            newIn.insert(d);
        }
        std::set<unsigned> newOut = gen;
        for (unsigned d : newIn)
          newOut.insert(d);
        if (newIn != inS[b] || newOut != outS[b]) {
          inS[b] = newIn;
          outS[b] = newOut;
          changed = true;
        }
      }
    }
    for (unsigned b = 0; b < n; ++b) {
      if (preds[b].size() >= 2 && inS[b].size() >= 2) {
        out.phis[b].push_back({b, symbols[s]});
      }
    }
  }

  // Deterministic phi order per block.
  for (auto& v : out.phis) {
    std::sort(v.begin(), v.end(),
              [](const SsaPhi& a, const SsaPhi& b) { return a.symbol < b.symbol; });
  }
  return out;
}

} // namespace kagami::midend
