// src/kagami/checkers/redundant_assignment.cpp
//
// Only plain `x = value` statements on private locals are candidates, and only
// when another assignment replaces the value unread. Silent by design: a last
// update nothing reads (keeping a cursor or a counter consistent), the
// initializer of a declaration (defensive initialisation), a reset to
// 0 / -1 / null, a value from a call (an unused result is another matter),
// assignments from macros, variables never read at all (UNUSED_VARIABLE) and
// variables the source mentions where the IR does not (inactive `#if`).

#include "checkers/redundant_assignment.h"

#include "midend/cfg.h"
#include "midend/reach.h"

#include <algorithm>
#include <set>

namespace kagami::checkers {

namespace {

using flow::K;
/// Behind a point: the variables still read, and the ones assigned again.
struct Live {
  std::set<int> read, stored;
  bool operator!=(const Live& o) const { return read != o.read || stored != o.stored; }
};

struct Store {
  const ir::Node* node = nullptr;
  const ir::Node* value = nullptr;
  int declId = -1;
};

void uses(const ir::Node& n, Live& live) {
  flow::walk(n, [&](const ir::Node& k) {
    if (k.kind == K::DeclRef && k.declId >= 0)
      live.read.insert(k.declId);
  });
}

/// Backward transfer of one statement or condition. `dead` receives the stores
/// whose value is overwritten before anything reads it.
void transfer(const ir::Node& node, Live& live, std::vector<Store>* dead) {
  const ir::Node& n = *flow::strip(&node);
  if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2 && n.kids[0] && n.kids[1]) {
    const ir::Node* target = flow::strip(n.kids[0]);
    if (target && target->kind == K::DeclRef && target->declId >= 0) {
      const int v = target->declId;
      if (dead && !live.read.count(v) && live.stored.count(v))
        dead->push_back({&n, n.kids[1], v});
      live.read.erase(v);
      live.stored.insert(v);
      transfer(*n.kids[1], live, dead);
      return;
    }
  }
  if (n.kind == K::DeclStmt || n.kind == K::Var) {
    const std::vector<ir::Node*> one{const_cast<ir::Node*>(&n)};
    const std::vector<ir::Node*>& vars = n.kind == K::Var ? one : n.kids;
    for (auto it = vars.rbegin(); it != vars.rend(); ++it) {
      if (!*it)
        continue;
      if ((*it)->kind == K::Var) {
        live.read.erase((*it)->declId);
        for (const ir::Node* init : (*it)->kids) {
          if (init)
            uses(*init, live);
        }
      } else {
        uses(**it, live);
      }
    }
    return;
  }
  if (n.kind == K::Binary && n.opSpelling == "," && n.kids.size() == 2 && n.kids[0] && n.kids[1]) {
    transfer(*n.kids[1], live, dead);
    transfer(*n.kids[0], live, dead);
    return;
  }
  uses(n, live);
}

} // namespace

RedundantAssignmentChecker::RedundantAssignmentChecker()
    : FlowChecker("KGM-STY-007", "REDUNDANT_ASSIGNMENT", "style", analysis::EngineKind::Lint, 2,
                  analysis::Impact::Low) {}

void RedundantAssignmentChecker::check(const flow::Function& fn,
                                       std::vector<analysis::Defect>& out) {
  if (fn.isOpaque())
    return;
  // Read somewhere: a variable nothing reads is UNUSED_VARIABLE's.
  std::set<int> read;
  bool candidates = false;
  {
    std::set<const ir::Node*> targets;
    flow::walk(fn.node, [&](const ir::Node& n) {
      if (n.kind == K::Binary && n.opSpelling == "=" && !n.kids.empty() && n.kids[0]) {
        targets.insert(flow::strip(n.kids[0]));
        candidates = true;
      }
      if (n.kind == K::DeclRef && n.declId >= 0 && !targets.count(&n))
        read.insert(n.declId);
    });
  }
  if (!candidates)
    return;

  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn.node));
  if (!cfg || !cfg->notes.empty())
    return;
  const size_t blocks = cfg->blocks.size();
  std::vector<Live> in(blocks);
  const auto liveOut = [&](const midend::CfgBlock& b) {
    Live live;
    for (const midend::CfgEdge& e : b.succs) {
      live.read.insert(in[e.target].read.begin(), in[e.target].read.end());
      live.stored.insert(in[e.target].stored.begin(), in[e.target].stored.end());
    }
    return live;
  };
  const auto through = [&](const midend::CfgBlock& b, std::vector<Store>* dead) {
    Live live = liveOut(b);
    if (b.cond)
      uses(*b.cond, live);
    for (auto it = b.stmts.rbegin(); it != b.stmts.rend(); ++it)
      transfer(**it, live, dead);
    return live;
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (size_t i = blocks; i-- > 0;) {
      Live live = through(cfg->blocks[i], nullptr);
      if (live != in[i]) {
        in[i] = std::move(live);
        changed = true;
      }
    }
  }

  const auto reach = midend::buildReachability(*cfg);
  std::vector<Store> dead;
  for (size_t i = 0; i < blocks; ++i) {
    if (reach.reachable[i])
      through(cfg->blocks[i], &dead);
  }
  std::sort(dead.begin(), dead.end(),
            [](const Store& a, const Store& b) { return a.node->loc.offset < b.node->loc.offset; });

  for (const Store& s : dead) {
    if (!read.count(s.declId) || !fn.isPrivate(s.declId) || fn.hasHiddenUse(s.declId) ||
        !fn.isWritten(*s.node))
      continue;
    const ir::Node* value = flow::stripCasts(s.value);
    if (!value || value->kind == K::NullLiteral || value->kind == K::InitList ||
        (value->floatValue && *value->floatValue == 0) || flow::hasSideEffects(*s.value))
      continue;
    if (const auto v = fn.constant(s.value); v && (*v == 0 || *v == -1))
      continue;
    const std::string& name = fn.variables.at(s.declId)->name;
    out.push_back(defect(fn, *s.node, 563,
                         "the value assigned to '" + name + "' is overwritten before it is read",
                         name));
  }
}

} // namespace kagami::checkers
