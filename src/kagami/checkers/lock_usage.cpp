// src/kagami/checkers/lock_usage.cpp
//
// Each mutex of a function is followed along the CFG through the states
// "as at entry", "held" and "released". Something is reported only when every
// way to the place agrees. A mutex is left alone when a lock may fail (a
// try-lock, or a result that is looked at), or when the expression naming it
// may name another object later.

#include "checkers/lock_usage.h"

#include "midend/cfg.h"
#include "midend/reach.h"

#include <algorithm>
#include <set>

namespace kagami::checkers {

namespace {

using flow::K;

enum class Op { None, Lock, SharedLock, Unlock, Try };

struct Api {
  const char* name;
  Op op;
  bool recursive; ///< taking it twice is allowed
};

constexpr Api kApis[] = {
    {"pthread_mutex_lock", Op::Lock, false},
    {"pthread_mutex_unlock", Op::Unlock, false},
    {"pthread_mutex_trylock", Op::Try, false},
    {"pthread_mutex_timedlock", Op::Try, false},
    {"pthread_spin_lock", Op::Lock, false},
    {"pthread_spin_unlock", Op::Unlock, false},
    {"pthread_spin_trylock", Op::Try, false},
    {"pthread_rwlock_wrlock", Op::Lock, false},
    {"pthread_rwlock_rdlock", Op::SharedLock, true},
    {"pthread_rwlock_unlock", Op::Unlock, false},
    {"pthread_rwlock_trywrlock", Op::Try, false},
    {"pthread_rwlock_tryrdlock", Op::Try, false},
    {"mtx_lock", Op::Lock, true},
    {"mtx_unlock", Op::Unlock, true},
    {"mtx_trylock", Op::Try, true},
    {"EnterCriticalSection", Op::Lock, true},
    {"LeaveCriticalSection", Op::Unlock, true},
    {"TryEnterCriticalSection", Op::Try, true},
    {"AcquireSRWLockExclusive", Op::Lock, false},
    {"ReleaseSRWLockExclusive", Op::Unlock, false},
    {"AcquireSRWLockShared", Op::SharedLock, true},
    {"ReleaseSRWLockShared", Op::Unlock, true},
};

struct Use {
  Op op = Op::None;
  bool recursive = false;
  const ir::Node* mutex = nullptr;
};

Use useOf(const ir::Node& n) {
  Use use;
  if (n.kind != K::Call || n.kids.empty())
    return use;
  const ir::Node* callee = flow::stripCasts(n.kids.front());
  if (!callee)
    return use;
  if (callee->kind == K::DeclRef && n.kids.size() >= 2) {
    for (const Api& api : kApis) {
      if (callee->name == api.name) {
        use.op = api.op;
        use.recursive = api.recursive;
        use.mutex = flow::stripCasts(n.kids[1]);
        if (use.mutex && use.mutex->kind == K::Unary && use.mutex->opSpelling == "&" &&
            !use.mutex->kids.empty())
          use.mutex = flow::stripCasts(use.mutex->kids[0]);
      }
    }
    return use;
  }
  // std::mutex and its relatives.
  if (callee->kind == K::MemberRef && !callee->kids.empty()) {
    const ir::Node* object = flow::stripCasts(callee->kids.front());
    const ir::Type* type = object ? object->type : nullptr;
    if (type && type->isPointer)
      type = type->pointee;
    if (!type || type->spelling.find("mutex") == std::string::npos ||
        type->spelling.find("lock") != std::string::npos) // unique_lock and the like
      return use;
    use.op = callee->name == "lock"       ? Op::Lock
             : callee->name == "unlock"   ? Op::Unlock
             : callee->name == "try_lock" ? Op::Try
                                          : Op::None;
    use.recursive = type->spelling.find("recursive") != std::string::npos;
    use.mutex = object;
  }
  return use;
}

enum : unsigned { kEntry = 1, kHeld = 2, kReleased = 4, kCalled = 8 };

struct Mutex {
  const ir::Node* node = nullptr;
  std::string name;
  bool local = false; ///< an automatic variable of this function
  bool recursive = false;
  bool ignored = false;
  bool unlocked = false; ///< the function unlocks it somewhere
};

std::string nameOf(const ir::Node& n) {
  const ir::Node* s = flow::stripCasts(&n);
  if (!s)
    return "mutex";
  if (s->kind == K::MemberRef)
    return s->kids.empty() ? s->name : nameOf(*s->kids[0]) + "." + s->name;
  if (s->kind == K::Unary && !s->kids.empty())
    return nameOf(*s->kids[0]);
  return s->name.empty() ? "mutex" : s->name;
}

} // namespace

LockUsageChecker::LockUsageChecker()
    : FlowChecker("KGM-CONC-005", "LOCK_MISUSE", "conc", analysis::EngineKind::Concurrency, 3,
                  analysis::Impact::High) {}

void LockUsageChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  std::map<std::string, Mutex> mutexes;
  std::set<const ir::Node*> calls; // lock and unlock calls
  flow::walk(fn.node, [&](const ir::Node& n) {
    const Use use = useOf(n);
    if (use.op == Op::None || !use.mutex)
      return;
    calls.insert(&n);
    Mutex& m = mutexes[flow::exprKey(*use.mutex)];
    if (!m.node) {
      m.node = use.mutex;
      m.name = nameOf(*use.mutex);
    }
    m.recursive = m.recursive || use.recursive;
    m.ignored = m.ignored || use.op == Op::Try || flow::hasSideEffects(*use.mutex);
    m.unlocked = m.unlocked || use.op == Op::Unlock;
  });
  if (mutexes.empty())
    return;

  std::set<int> written;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if ((flow::isAssignment(n) || flow::isIncrement(n)) && !n.kids.empty()) {
      const ir::Node* target = flow::strip(n.kids[0]);
      if (target && target->kind == K::DeclRef)
        written.insert(target->declId);
    }
  });
  const bool recursiveAttribute =
      fn.source() && fn.source()->find("RECURSIVE") != std::string::npos;
  for (auto& [key, m] : mutexes) {
    m.recursive = m.recursive || recursiveAttribute;
    // Indices and pointers that change name other objects.
    m.ignored = m.ignored || flow::any(*m.node, [&](const ir::Node& n) {
                  return n.kind == K::DeclRef && written.count(n.declId);
                });
    const ir::Node* root = flow::stripCasts(m.node);
    if (root && root->kind == K::DeclRef) {
      const auto it = fn.variables.find(root->declId);
      m.local = it != fn.variables.end() && !it->second->hasStaticStorage &&
                !fn.parameters.count(root->declId) && !it->second->type->isPointer &&
                it->second->type->canonicalKind != ir::Type::Kind::Pointer;
    }
  }

  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn.node));
  if (!cfg || !cfg->notes.empty() || cfg->blocks.empty())
    return;
  // A lock in a condition may have failed on one of the branches.
  for (const midend::CfgBlock& b : cfg->blocks) {
    if (!b.cond)
      continue;
    flow::walk(*b.cond, [&](const ir::Node& n) {
      const Use use = useOf(n);
      if (use.op != Op::None && use.mutex)
        mutexes[flow::exprKey(*use.mutex)].ignored = true;
    });
  }
  // A lock whose result is looked at may have failed.
  std::set<const ir::Node*> discarded;
  for (const midend::CfgBlock& b : cfg->blocks) {
    for (const ir::Node* s : b.stmts)
      discarded.insert(flow::stripCasts(s));
  }
  flow::walk(fn.node, [&](const ir::Node& n) {
    const Use use = useOf(n);
    if ((use.op == Op::Lock || use.op == Op::SharedLock) && use.mutex && !discarded.count(&n))
      mutexes[flow::exprKey(*use.mutex)].ignored = true;
  });
  const auto reach = midend::buildReachability(*cfg);

  for (auto& [key, m] : mutexes) {
    if (m.ignored)
      continue;
    std::vector<unsigned> in(cfg->blocks.size(), 0);
    in[0] = kEntry;
    // The effect of one statement; `report` is null while iterating.
    const auto apply = [&](const ir::Node& s, unsigned& state,
                           std::vector<analysis::Defect>* report) {
      flow::walk(s, [&](const ir::Node& n) {
        if (n.kind != K::Call)
          return;
        const Use use = useOf(n);
        if (use.op != Op::None && use.mutex && flow::exprKey(*use.mutex) == key) {
          // Code called in between may have locked or unlocked a shared mutex.
          const bool sure = m.local || !(state & kCalled);
          const unsigned known = state & ~kCalled;
          if (use.op == Op::Lock) {
            if (report && sure && known == kHeld && !m.recursive)
              report->push_back(defect(fn, n, 764, "'" + m.name + "' is locked while already held",
                                       m.name));
            state = kHeld;
          } else if (use.op == Op::SharedLock) {
            state = kHeld;
          } else if (use.op == Op::Unlock) {
            if (report && sure && known == kReleased && !m.recursive)
              report->push_back(
                  defect(fn, n, 765, "'" + m.name + "' is unlocked a second time", m.name));
            else if (report && known == kEntry && m.local)
              report->push_back(defect(fn, n, 832,
                                       "'" + m.name + "' is unlocked but was never locked",
                                       m.name));
            state = kReleased;
          }
        } else if (!calls.count(&n)) {
          // A call given the mutex may do anything to it.
          const bool given = std::any_of(n.kids.begin(), n.kids.end(), [&](const ir::Node* a) {
            return a && flow::any(*a, [&](const ir::Node& k) {
                     return flow::exprKey(k) == key;
                   });
          });
          const ir::Node* callee = n.kids.empty() ? nullptr : flow::stripCasts(n.kids[0]);
          const bool init = callee && callee->name.find("_init") != std::string::npos;
          if (given && !init && !(callee && callee->name.rfind("pthread_cond", 0) == 0))
            state = kEntry | kHeld | kReleased;
          state |= kCalled;
        }
      });
    };
    for (bool changed = true; changed;) {
      changed = false;
      for (const midend::CfgBlock& b : cfg->blocks) {
        unsigned state = in[b.id];
        for (const ir::Node* s : b.stmts)
          apply(*s, state, nullptr);
        for (const midend::CfgEdge& e : b.succs) {
          if ((in[e.target] | state) != in[e.target]) {
            in[e.target] |= state;
            changed = true;
          }
        }
      }
    }

    // The state at each way out, in source order.
    struct Exit {
      const ir::Node* node = nullptr;
      unsigned state = 0;
    };
    std::vector<Exit> exits;
    bool fallsOff = false;
    unsigned fallState = 0;
    for (const midend::CfgBlock& b : cfg->blocks) {
      if (!reach.reachable[b.id])
        continue;
      unsigned state = in[b.id];
      for (const ir::Node* s : b.stmts) {
        apply(*s, state, &out);
        if (s->kind == K::Return)
          exits.push_back({s, state});
      }
      if (cfg->fallthroughExit == b.id && b.succs.empty()) {
        fallsOff = true;
        fallState = state;
      }
    }
    if (!m.unlocked || exits.empty())
      continue;
    std::sort(exits.begin(), exits.end(), [](const Exit& a, const Exit& b) {
      return a.node->loc.offset < b.node->loc.offset;
    });
    // Code whose last way out releases the mutex forgot it on the others. When
    // the last way out keeps it, the function is one that acquires.
    const unsigned last = fallsOff ? fallState : exits.back().state;
    if ((last & ~kCalled) != kReleased)
      continue;
    for (const Exit& e : exits) {
      if ((e.state & ~kCalled) == kHeld)
        out.push_back(
            defect(fn, *e.node, 667, "returns while '" + m.name + "' is still locked", m.name));
    }
  }
}

} // namespace kagami::checkers
