// src/kagami/midend/da.cpp — definite assignment implementation.
//
// Spec trace: 02-architecture §3.4; impl 0003 T-11.

#include "midend/da.h"

#include "midend/defuse.h"

#include <unordered_map>

namespace kagami::midend {

namespace {

void mapSubtree(ir::Node* n, unsigned block, std::unordered_map<int, unsigned>& map) {
  if (!n)
    return;
  map[n->id] = block;
  for (ir::Node* k : n->kids)
    mapSubtree(k, block, map);
}

/// Symbols a statement (subtree) definitely assigns: Var with children
/// (initializer), or assignment to a DeclRef LHS (plain `=` and compound
/// `+=` etc. — a compound assign writes the symbol; the "must be assigned
/// before" read requirement is statement-precision territory, v0 keeps
/// block granularity).
void collectAssigned(const ir::Node& n, std::set<std::string>& out) {
  switch (n.kind) {
  case ir::Node::Kind::Var:
    if (!n.name.empty() && !n.kids.empty())
      out.insert(n.name);
    break;
  case ir::Node::Kind::Binary:
  case ir::Node::Kind::Unary: {
    static const char* kAssignOps[] = {
        "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    bool assign = false;
    for (const char* o : kAssignOps) {
      if (n.opSpelling == o) {
        assign = true;
        break;
      }
    }
    if (assign && !n.kids.empty()) {
      const ir::Node* lhs = n.kids[0];
      while (lhs &&
             (lhs->kind == ir::Node::Kind::ParenExpr || lhs->kind == ir::Node::Kind::Unexposed) &&
             lhs->kids.size() == 1) {
        lhs = lhs->kids.front();
      }
      if (lhs && lhs->kind == ir::Node::Kind::DeclRef && !lhs->name.empty())
        out.insert(lhs->name);
    }
    break;
  }
  default:
    break;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      collectAssigned(*k, out);
  }
}

/// Forward MUST fixed point.
///   entry[0] = entryAssigned (params)
///   entry[b] = ∩_{p ∈ preds(b)} (entry[p] ∪ assigned[p])
/// Unreachable block (no preds): entryAssigned (conservative).
std::vector<std::set<std::string>>
assignedOnFlow(size_t n, const std::vector<std::vector<unsigned>>& preds,
               const std::set<std::string>& entryAssigned,
               const std::vector<std::set<std::string>>& assigned) {
  std::vector<std::set<std::string>> entry(n);
  entry[0] = entryAssigned;
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t b = 1; b < n; ++b) {
      std::set<std::string> next;
      if (preds[b].empty()) {
        next = entryAssigned;
      } else {
        bool first = true;
        for (unsigned p : preds[b]) {
          std::set<std::string> outP = entry[p];
          for (const std::string& s : assigned[p])
            outP.insert(s);
          if (first) {
            next = outP;
            first = false;
          } else {
            std::set<std::string> inter;
            for (const std::string& s : next) {
              if (outP.count(s))
                inter.insert(s);
            }
            next.swap(inter);
          }
        }
      }
      if (next != entry[b]) {
        entry[b].swap(next);
        changed = true;
      }
    }
  }
  return entry;
}

} // namespace

DAResult buildDefiniteAssignment(const Cfg& cfg, const ir::Node& fn) {
  DAResult out;
  if (cfg.blocks.empty() || fn.kind != ir::Node::Kind::Function)
    return out;
  const size_t n = cfg.blocks.size();
  out.assignedOnEntry.assign(n, {});

  // Preds.
  std::vector<std::vector<unsigned>> preds(n);
  for (unsigned b = 0; b < n; ++b) {
    for (const CfgEdge& e : cfg.blocks[b].succs) {
      if (e.target < n)
        preds[e.target].push_back(b);
    }
  }

  // Node → block map.
  std::unordered_map<int, unsigned> nodeBlock;
  for (unsigned b = 0; b < n; ++b) {
    for (ir::Node* s : cfg.blocks[b].stmts)
      mapSubtree(s, b, nodeBlock);
  }

  // Per-block assigned sets (transfer function).
  std::vector<std::set<std::string>> assigned(n);
  for (unsigned b = 0; b < n; ++b) {
    for (ir::Node* s : cfg.blocks[b].stmts) {
      if (s)
        collectAssigned(*s, assigned[b]);
    }
  }

  // Params are assigned at function entry.
  std::set<std::string> entryAssigned;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      entryAssigned.insert(k->name);
  }

  out.assignedOnEntry = assignedOnFlow(n, preds, entryAssigned, assigned);

  // Uninit reads: Use points whose symbol is not assigned on block entry.
  std::vector<DefUsePoint> du = buildDefUse(fn);
  for (const DefUsePoint& p : du) {
    if (p.kind != DefUseKind::Use || !p.node)
      continue;
    auto blk = nodeBlock.find(p.node->id);
    if (blk == nodeBlock.end())
      continue;
    if (!out.assignedOnEntry[blk->second].count(p.symbol)) {
      out.uninitReads.push_back({p.symbol, p.node, blk->second});
    }
  }
  return out;
}

} // namespace kagami::midend
