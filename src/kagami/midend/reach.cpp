// src/kagami/midend/reach.cpp — reachability implementation.
//
// Spec trace: 02-architecture §3.3/§3.4; impl 0003 T-09.

#include "midend/reach.h"

#include <queue>

namespace kagami::midend {

ReachResult buildReachability(const Cfg& cfg) {
  ReachResult out;
  const size_t n = cfg.blocks.size();
  out.reachable.assign(n, false);
  if (n == 0)
    return out;

  // Forward BFS from the entry block.
  std::queue<unsigned> q;
  out.reachable[0] = true;
  q.push(0);
  while (!q.empty()) {
    unsigned b = q.front();
    q.pop();
    for (const CfgEdge& e : cfg.blocks[b].succs) {
      if (e.target < n && !out.reachable[e.target]) {
        out.reachable[e.target] = true;
        q.push(e.target);
      }
    }
  }

  for (unsigned i = 0; i < n; ++i) {
    if (!out.reachable[i])
      out.unreachable.push_back(i);
  }
  return out;
}

} // namespace kagami::midend
