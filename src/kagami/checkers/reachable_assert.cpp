// src/kagami/checkers/reachable_assert.cpp
//
// Two proofs, both inside one function:
//  - the variables of the condition hold constants set on the way to the
//    assert, and the condition is false for them;
//  - a variable of the condition may hold a number read from outside (scanf,
//    atoi of a received string) that no condition or call has looked at.
// `assert(0)`, `assert(!"...")` and other conditions without variables mark
// code that must not be reached and are left alone.

#include "checkers/reachable_assert.h"

#include "midend/cfg.h"

#include <algorithm>
#include <functional>
#include <set>

namespace kagami::checkers {

namespace {

using flow::K;

bool failsAssert(const ir::Node& n) {
  return flow::any(n, [](const ir::Node& k) {
    if (k.kind != K::Call || k.kids.empty())
      return false;
    const ir::Node* callee = flow::stripCasts(k.kids.front());
    if (!callee || callee->kind != K::DeclRef)
      return false;
    static const std::set<std::string> names{"__assert_fail", "_wassert",      "_assert",
                                             "__assert_rtn",  "__assert_func", "__assert"};
    return names.count(callee->name) != 0;
  });
}

/// The condition of the assert `n` expands to, or null.
const ir::Node* assertedBy(const ir::Node& n) {
  const ir::Node* e = nullptr;
  if ((n.kind == K::If || n.kind == K::Conditional) && n.kids.size() == 3 && n.kids[2] &&
      failsAssert(*n.kids[2]))
    e = n.kids[0];
  else if (n.kind == K::Binary && n.opSpelling == "||" && n.kids.size() == 2 && n.kids[1] &&
           failsAssert(*n.kids[1]))
    e = n.kids[0];
  // !!(x), static_cast<bool>(x)
  for (e = flow::stripCasts(e); e && e->kind == K::Unary && e->opSpelling == "!";) {
    const ir::Node* inner = flow::stripCasts(e->kids.empty() ? nullptr : e->kids[0]);
    if (!inner || inner->kind != K::Unary || inner->opSpelling != "!" || inner->kids.empty())
      break;
    e = flow::stripCasts(inner->kids[0]);
  }
  return e;
}

bool mentions(const ir::Node& n, int declId) {
  return flow::any(n, [&](const ir::Node& k) {
    return (k.kind == K::DeclRef || k.kind == K::Var) && k.declId == declId;
  });
}

bool writes(const ir::Node& n, int declId) {
  return flow::any(n, [&](const ir::Node& k) {
    if (k.kind == K::Var && k.declId == declId)
      return true;
    if (!(flow::isAssignment(k) || flow::isIncrement(k)) || k.kids.empty())
      return false;
    const ir::Node* target = flow::strip(k.kids[0]);
    return target && target->kind == K::DeclRef && target->declId == declId;
  });
}

/// Path of nodes from `root` to `target`.
bool pathTo(const ir::Node& root, const ir::Node& target, std::vector<const ir::Node*>& path) {
  path.push_back(&root);
  if (&root == &target)
    return true;
  for (const ir::Node* k : root.kids) {
    if (k && pathTo(*k, target, path))
      return true;
  }
  path.pop_back();
  return false;
}

/// The constant every way to the end of `path` leaves in `declId`.
std::optional<long long> valueAt(const flow::Function& fn,
                                 const std::vector<const ir::Node*>& path, int declId) {
  for (size_t i = path.size() - 1; i > 0; --i) {
    const ir::Node& parent = *path[i - 1];
    const ir::Node* child = path[i];
    if (parent.kind == K::Compound) {
      // A case label may jump behind the assignment.
      if (i >= 2 && path[i - 2]->kind == K::Switch)
        return std::nullopt;
      const auto at = std::find(parent.kids.begin(), parent.kids.end(), child);
      for (auto it = at; it != parent.kids.begin();) {
        const ir::Node* s = *--it;
        if (!s || !mentions(*s, declId))
          continue;
        const ir::Node* n = flow::strip(s);
        if (n->kind == K::DeclStmt) {
          for (const ir::Node* v : n->kids) {
            if (v && v->declId == declId)
              return v->kids.empty() ? std::nullopt : fn.constant(v->kids.back());
          }
        }
        if (n->kind == K::Binary && n->opSpelling == "=" && n->kids.size() == 2) {
          const ir::Node* target = flow::strip(n->kids[0]);
          if (target && target->kind == K::DeclRef && target->declId == declId)
            return fn.constant(n->kids[1]);
        }
        if (writes(*s, declId))
          return std::nullopt;
      }
    } else if (parent.kind == K::For || parent.kind == K::While || parent.kind == K::DoWhile ||
               parent.kind == K::Switch || parent.kind == K::ForRange) {
      if (writes(parent, declId))
        return std::nullopt;
    } else {
      // The condition of an if that runs before the branch.
      for (const ir::Node* k : parent.kids) {
        if (k == child)
          break;
        if (k && writes(*k, declId))
          return std::nullopt;
      }
    }
  }
  return std::nullopt;
}

const ir::Node* calleeOf(const ir::Node& call) {
  if (call.kind != K::Call || call.kids.empty())
    return nullptr;
  const ir::Node* f = flow::stripCasts(call.kids.front());
  return f && f->kind == K::DeclRef ? f : nullptr;
}

/// The variable a buffer or address argument names.
int variableIn(const ir::Node* n) {
  n = flow::stripCasts(n);
  while (n && ((n->kind == K::Unary && n->opSpelling == "&") || n->kind == K::ArraySubscript) &&
         !n->kids.empty())
    n = flow::stripCasts(n->kids[0]);
  return n && n->kind == K::DeclRef ? n->declId : -1;
}

/// Variables that may hold a number from outside, followed through a function.
class Input {
 public:
  Input(const flow::Function& fn) : fn_(fn) {
    flow::walk(fn.node, [&](const ir::Node& n) {
      const ir::Node* f = calleeOf(n);
      if (!f)
        return;
      // Which argument receives outside data.
      size_t at = 0;
      if (f->name == "fgets" || f->name == "fgetws" || f->name == "gets" || f->name == "fread")
        at = 1;
      else if (f->name == "recv" || f->name == "read" || f->name == "recvfrom")
        at = 2;
      if (at && at < n.kids.size())
        buffers_.insert(variableIn(n.kids[at]));
    });
    buffers_.erase(-1);
  }

  /// The effect of one statement on the set of variables holding input.
  void apply(const ir::Node& n, std::set<int>& held) const {
    for (const ir::Node* k : n.kids) {
      if (k)
        apply(*k, held);
    }
    if (const ir::Node* f = calleeOf(n)) {
      const bool scan = f->name == "scanf" || f->name == "fscanf" || f->name == "wscanf" ||
                        f->name == "fwscanf";
      const bool print = f->name.find("print") != std::string::npos;
      for (size_t i = 1; i < n.kids.size(); ++i) {
        const int v = variableIn(n.kids[i]);
        if (v < 0 || buffers_.count(v))
          continue;
        const ir::Node* a = flow::stripCasts(n.kids[i]);
        if (scan && a && a->kind == K::Unary && a->opSpelling == "&")
          held.insert(v);
        else if (!print)
          held.erase(v); // the callee may have checked or replaced it
      }
    } else if (n.kind == K::Var && !n.kids.empty()) {
      set(n.declId, *n.kids.back(), held);
    } else if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2) {
      const ir::Node* target = flow::strip(n.kids[0]);
      if (target && target->kind == K::DeclRef)
        set(target->declId, *n.kids[1], held);
    }
  }

 private:
  bool outside(const ir::Node& value, const std::set<int>& held) const {
    const ir::Node* n = flow::stripCasts(&value);
    if (!n)
      return false;
    if (n->kind == K::DeclRef)
      return held.count(n->declId) != 0;
    if (n->kind == K::Binary &&
        (n->opSpelling == "+" || n->opSpelling == "-" || n->opSpelling == "*"))
      return std::any_of(n->kids.begin(), n->kids.end(),
                         [&](const ir::Node* k) { return k && outside(*k, held); });
    const ir::Node* f = calleeOf(*n);
    if (!f)
      return false;
    if (f->name == "getchar" || f->name == "fgetc" || f->name == "getc")
      return true;
    static const std::set<std::string> parsers{"atoi",    "atol",     "atoll",   "atof",
                                               "strtol",  "strtoul",  "strtoll", "strtoull",
                                               "strtod",  "_wtoi",    "_wtol",   "wcstol",
                                               "wcstoul"};
    if (!parsers.count(f->name) || n->kids.size() < 2)
      return false;
    const ir::Node* text = flow::stripCasts(n->kids[1]);
    const ir::Node* source = text ? calleeOf(*text) : nullptr;
    if (source && source->name == "getenv")
      return true;
    const int v = variableIn(n->kids[1]);
    if (buffers_.count(v))
      return true;
    const auto it = fn_.variables.find(v); // argv[i]
    return fn_.node.name == "main" && it != fn_.variables.end() && fn_.parameters.count(v) &&
           it->second->type && it->second->type->isPointer;
  }

  void set(int declId, const ir::Node& value, std::set<int>& held) const {
    if (outside(value, held))
      held.insert(declId);
    else
      held.erase(declId);
  }

  const flow::Function& fn_;
  std::set<int> buffers_;
};

} // namespace

ReachableAssertChecker::ReachableAssertChecker()
    : FlowChecker("KGM-LOG-015", "REACHABLE_ASSERT", "log", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void ReachableAssertChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  std::vector<std::pair<const ir::Node*, const ir::Node*>> asserts; // node, condition
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (const ir::Node* e = assertedBy(n))
      asserts.emplace_back(&n, e);
  });
  if (asserts.empty() || fn.isOpaque() ||
      flow::any(fn.node, [](const ir::Node& n) { return n.kind == K::Goto || n.kind == K::Label; }))
    return;

  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn.node));
  if (!cfg || !cfg->notes.empty())
    return;
  const Input input(fn);
  // What may hold input at the start of each block (union over the ways in).
  std::vector<std::set<int>> in(cfg->blocks.size());
  // A condition that reads a variable has looked at it. `scanf("%d", &n) != 1`
  // only checks that something was read.
  const auto throughCondition = [](const midend::CfgBlock& b, std::set<int>& held) {
    if (!b.cond)
      return;
    std::function<bool(const ir::Node&, int)> reads = [&](const ir::Node& n, int v) {
      if (n.kind == K::Unary && n.opSpelling == "&")
        return false;
      if (n.kind == K::DeclRef)
        return n.declId == v;
      return std::any_of(n.kids.begin(), n.kids.end(),
                         [&](const ir::Node* k) { return k && reads(*k, v); });
    };
    std::erase_if(held, [&](int v) { return reads(*b.cond, v); });
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (const midend::CfgBlock& b : cfg->blocks) {
      std::set<int> held = in[b.id];
      for (const ir::Node* s : b.stmts)
        input.apply(*s, held);
      if (b.cond)
        input.apply(*b.cond, held);
      throughCondition(b, held);
      for (const midend::CfgEdge& e : b.succs) {
        const size_t before = in[e.target].size();
        in[e.target].insert(held.begin(), held.end());
        changed = changed || before != in[e.target].size();
      }
    }
  }

  for (const auto& [node, condition] : asserts) {
    std::set<int> vars;
    std::string name;
    bool plain = true;  // variables and constants only
    bool locals = true; // all of them private
    flow::walk(*condition, [&](const ir::Node& k) {
      if (k.kind == K::DeclRef && !fn.constant(&k)) {
        const auto it = fn.variables.find(k.declId);
        plain = plain && it != fn.variables.end() && !it->second->hasStaticStorage;
        locals = locals && fn.isPrivate(k.declId);
        if (vars.insert(k.declId).second && name.empty())
          name = k.name;
      }
      plain = plain && k.kind != K::Call && k.kind != K::SizeOf && !flow::isAssignment(k) &&
              !flow::isIncrement(k);
    });
    if (vars.empty() || !plain)
      continue;

    std::vector<const ir::Node*> path;
    if (!pathTo(fn.node, *node, path))
      continue;
    std::map<int, long long> values;
    for (const int v : vars) {
      if (const auto value = locals ? valueAt(fn, path, v) : std::nullopt)
        values[v] = *value;
    }
    if (const auto result = fn.constant(condition, &values); result && *result == 0) {
      out.push_back(defect(fn, *node, 617,
                           "the assert always fails: its condition is false for the value '" +
                               name + "' holds here",
                           name));
      continue;
    }

    // Input that nothing has looked at.
    for (const midend::CfgBlock& b : cfg->blocks) {
      std::set<int> held = in[b.id];
      bool found = false;
      for (const ir::Node* s : b.stmts) {
        if (flow::any(*s, [&](const ir::Node& k) { return &k == node; })) {
          found = true;
          break;
        }
        input.apply(*s, held);
      }
      if (!found)
        continue;
      const auto it = std::find_if(vars.begin(), vars.end(),
                                   [&](int v) { return held.count(v) != 0; });
      if (it != vars.end()) {
        const std::string& read = fn.variables.at(*it)->name;
        out.push_back(defect(fn, *node, 617,
                             "outside input can make the assert fail: '" + read +
                                 "' is read and not checked",
                             read));
      }
      break;
    }
  }
}

} // namespace kagami::checkers
