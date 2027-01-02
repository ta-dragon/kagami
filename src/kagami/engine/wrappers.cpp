// src/kagami/engine/wrappers.cpp

#include "engine/wrappers.h"

#include "engine/engine_impl.h"
#include "ir/ir_dump.h" // collectFunctions

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

void visit(const ir::Node& n, const std::function<void(const ir::Node&)>& f) {
  f(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      visit(*k, f);
  }
}

/// Without parentheses, casts and wrappers.
const ir::Node* bare(const ir::Node* n) {
  n = strip(n);
  while (n && n->kind == K::Cast && !n->kids.empty())
    n = strip(n->kids.back());
  return n;
}

const ir::Node* calleeOf(const ir::Node& call) {
  return call.kind == K::Call && !call.kids.empty() ? bare(call.kids.front()) : nullptr;
}

std::vector<const ir::Node*> parametersOfFunction(const ir::Node& fn) {
  std::vector<const ir::Node*> out;
  for (const ir::Node* k : fn.kids) {
    if (k && k->kind == K::ParmVar)
      out.push_back(k);
  }
  return out;
}

/// The parameter `e` is read from: `p`, `p->a`, `p->a.b`, `&p->a`, `*p`. An
/// index of parametersOfFunction, -1 for a member of `this`.
std::optional<int> rootParameter(const ir::Node* e, const std::vector<const ir::Node*>& params) {
  for (e = bare(e); e; e = bare(e->kids.front())) {
    if (e->kind == K::DeclRef) {
      for (size_t i = 0; i < params.size(); ++i) {
        if (e->declId >= 0 && params[i]->declId == e->declId)
          return static_cast<int>(i);
      }
      return std::nullopt;
    }
    if (e->name == "CXXThisExpr")
      return -1;
    if (e->kind == K::MemberRef && e->kids.empty())
      return -1;
    const bool through = e->kind == K::MemberRef || e->kind == K::ArraySubscript ||
                         (e->kind == K::Unary && (e->opSpelling == "&" || e->opSpelling == "*"));
    if (!through || e->kids.empty())
      return std::nullopt;
  }
  return std::nullopt;
}

/// An atomic or C++ operation that counts down.
bool countsDown(const std::string& name) {
  std::string low = name;
  std::transform(low.begin(), low.end(), low.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (low == "operator--" || low == "fetch_sub")
    return true;
  const bool counter =
      low.find("atomic") != std::string::npos || low.find("sync_") != std::string::npos ||
      low.find("interlocked") != std::string::npos || low.find("refcount") != std::string::npos;
  return counter && (low.find("sub") != std::string::npos || low.find("dec") != std::string::npos);
}

/// The counter `n` decrements: `--c`, `c -= 1`, `c = c - 1`, `dec(&c)`.
const ir::Node* decremented(const ir::Node& n) {
  if (n.kids.empty())
    return nullptr;
  if (n.kind == K::Unary && n.opSpelling == "--")
    return n.kids.front();
  if (n.kind == K::Binary && n.opSpelling == "-=")
    return n.kids.front();
  if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2) {
    const ir::Node* r = bare(n.kids[1]);
    const ir::Node* l = bare(n.kids[0]);
    if (r && l && r->kind == K::Binary && r->opSpelling == "-" && r->kids.size() == 2) {
      const ir::Node* from = bare(r->kids[0]);
      if (from && from->kind == l->kind && from->declId == l->declId && l->declId >= 0)
        return n.kids.front();
    }
    return nullptr;
  }
  // `__atomic_sub_fetch(&c, 1, order)`: the builtin leaves only its operands.
  if (n.kind == K::Unexposed && n.kids.size() == 3) {
    const ir::Node* at = bare(n.kids[0]);
    const bool one = std::any_of(n.kids.begin() + 1, n.kids.end(), [](const ir::Node* k) {
      const ir::Node* v = bare(k);
      return v && v->kind == K::IntegerLiteral && v->intValue && *v->intValue == 1;
    });
    return one && at && at->kind == K::Unary && at->opSpelling == "&" ? n.kids[0] : nullptr;
  }
  // `--refs` of a class type: the operator follows its operand.
  if (n.kind == K::Call && n.kids.size() == 2) {
    const ir::Node* op = bare(n.kids[1]);
    if (op && op->kind == K::DeclRef && op->name == "operator--")
      return n.kids[0];
  }
  if (const ir::Node* callee = calleeOf(n)) {
    const std::string& name = callee->name.empty() ? callee->method : callee->name;
    if (!countsDown(name))
      return nullptr;
    if (callee->kind == K::MemberRef && !callee->kids.empty())
      return callee->kids.front(); // refs.fetch_sub(1)
    return n.kids.size() > 1 ? n.kids[1] : nullptr;
  }
  return nullptr;
}

/// The member a counter is, through `&`: its declId, or -1.
int memberOf(const ir::Node* e) {
  e = bare(e);
  while (e && e->kind == K::Unary && e->opSpelling == "&" && !e->kids.empty())
    e = bare(e->kids.front());
  return e && e->kind == K::MemberRef ? e->declId : -1;
}

/// The condition of a statement or expression that branches.
const ir::Node* conditionOf(const ir::Node& n) {
  if (n.kind == K::If) {
    size_t at = n.stringValue == "i" ? 1 : 0;
    while (at < n.kids.size() && n.kids[at] &&
           (n.kids[at]->kind == K::DeclStmt || n.kids[at]->kind == K::Var))
      ++at;
    return at < n.kids.size() ? n.kids[at] : nullptr;
  }
  if (n.kind == K::While)
    return n.kids.size() >= 2 ? n.kids[n.kids.size() - 2] : nullptr;
  if (n.kind == K::DoWhile)
    return n.kids.size() >= 2 ? n.kids[1] : nullptr;
  if (n.kind == K::Conditional)
    return n.kids.empty() ? nullptr : n.kids[0];
  return nullptr;
}

bool isZeroOrNull(const ir::Node* n);

/// Does `e`, true (or false, when `negated`), say an argument is not valid: a
/// null pointer, or a value out of a range? A flag or a mode selects what the
/// function does; that is not this.
bool rejects(const ir::Node* e, bool negated) {
  e = bare(e);
  if (!e)
    return false;
  if (e->kind == K::Unary && e->opSpelling == "!" && !e->kids.empty())
    return rejects(e->kids.front(), !negated);
  if (e->kind == K::Binary && e->kids.size() == 2) {
    const std::string& op = e->opSpelling;
    if (op == "||" || op == "&&")
      return rejects(e->kids[0], negated) && rejects(e->kids[1], negated);
    if (op == "<" || op == ">" || op == "<=" || op == ">=")
      return true;
    if (op == "==" || op == "!=") {
      const bool left = isZeroOrNull(e->kids[0]);
      return (left || isZeroOrNull(e->kids[1])) && isPointerType(typeOf(e->kids[left ? 1 : 0])) &&
             (op == "==") != negated;
    }
    return false;
  }
  return negated && isPointerType(typeOf(e));
}

bool isZeroOrNull(const ir::Node* n) {
  if (!n)
    return false;
  if (ir::isNullConstant(n))
    return true;
  const ir::Node* s = bare(n);
  return s && s->kind == K::IntegerLiteral && s->intValue && *s->intValue == 0;
}

} // namespace

bool WrapperFacts::small(const ir::Node& fn, const midend::Cfg& cfg) {
  if (cfg.blocks.size() > 10)
    return false;
  size_t nodes = 0;
  visit(fn, [&](const ir::Node&) { ++nodes; });
  return nodes <= 120;
}

bool WrapperFacts::releasesReference(const ir::Node& fn) {
  const auto [slot, added] = reference_.emplace(&fn, false);
  if (!added)
    return slot->second;
  const std::vector<const ir::Node*> params = parametersOfFunction(fn);
  // Counters this function decrements, by the object they belong to.
  std::map<int, std::set<int>> counters; // parameter → member declIds
  std::set<int> inCondition;             // members a condition reads
  std::set<int> givenOn;                 // parameters passed on or deleted
  visit(fn, [&](const ir::Node& n) {
    if (const ir::Node* c = decremented(n)) {
      const auto root = rootParameter(c, params);
      const int member = memberOf(c);
      if (root && member >= 0)
        counters[*root].insert(member);
    }
    if (const ir::Node* cond = conditionOf(n)) {
      visit(*cond, [&](const ir::Node& e) {
        if (e.kind == K::MemberRef && e.declId >= 0)
          inCondition.insert(e.declId);
      });
    }
    if (n.kind == K::Delete && !n.kids.empty()) {
      if (const auto root = rootParameter(n.kids.front(), params))
        givenOn.insert(*root);
    }
    if (calleeOf(n) && !decremented(n)) {
      for (size_t i = 1; i < n.kids.size(); ++i) {
        if (const auto root = rootParameter(n.kids[i], params))
          givenOn.insert(*root);
      }
    }
  });
  for (const auto& [root, members] : counters) {
    const bool tested = std::any_of(members.begin(), members.end(),
                                    [&](int m) { return inCondition.count(m) != 0; });
    if (tested && givenOn.count(root))
      slot->second = true;
  }
  return slot->second;
}

const std::set<size_t>* WrapperFacts::precondition(const ir::Node& fn, const ir::Node* ret) {
  const auto [slot, added] = guards_.emplace(&fn, std::map<const ir::Node*, std::set<size_t>>{});
  if (added) {
    const std::vector<const ir::Node*> params = parametersOfFunction(fn);
    // A parameter the function changes no longer holds what the caller passed.
    std::set<int> changed;
    visit(fn, [&](const ir::Node& n) {
      const bool write = (n.kind == K::Binary && isAssignOp(n.opSpelling)) ||
                         (n.kind == K::Unary &&
                          (n.opSpelling == "++" || n.opSpelling == "--" || n.opSpelling == "&"));
      if (!write || n.kids.empty())
        return;
      const ir::Node* to = bare(n.kids.front());
      if (to && to->kind == K::DeclRef)
        changed.insert(to->declId);
    });
    // The parameters a condition reads; nullopt when it reads anything else.
    const auto parametersRead = [&](const ir::Node& cond) {
      std::optional<std::set<size_t>> out{std::in_place};
      visit(cond, [&](const ir::Node& e) {
        if (!out)
          return;
        if (e.kind == K::Call) {
          out.reset();
        } else if (e.kind == K::DeclRef) {
          if (e.type && e.type->canonicalKind == ir::Type::Kind::Function)
            return;
          const ir::Node* d =
              tu_ && tu_->arena && e.refId >= 0 ? tu_->arena->node(e.refId) : nullptr;
          if (d && d->kind == K::EnumConstant)
            return;
          const auto root = rootParameter(&e, params);
          if (root && *root >= 0 && !changed.count(e.declId))
            out->insert(static_cast<size_t>(*root));
          else
            out.reset();
        }
      });
      return out;
    };
    const std::function<void(const ir::Node&, const std::set<size_t>&)> walk =
        [&](const ir::Node& n, const std::set<size_t>& under) {
          if (n.kind == K::Return) {
            if (!under.empty() && !n.kids.empty() && ir::isNullConstant(n.kids.front()))
              slot->second.emplace(&n, under);
            return;
          }
          const ir::Node* cond = n.kind == K::If ? conditionOf(n) : nullptr;
          if (n.kind == K::Switch)
            return;
          std::optional<std::set<size_t>> read;
          if (cond)
            read = parametersRead(*cond);
          bool after = false; // past the condition: `then`, then `else`
          bool otherwise = false;
          for (const ir::Node* k : n.kids) {
            if (!k)
              continue;
            if (!cond || !after) {
              walk(*k, under);
              after = k == cond;
              continue;
            }
            // What a local, a call or a flag decides is no precondition.
            if (read && rejects(cond, otherwise)) {
              std::set<size_t> inside = under;
              inside.insert(read->begin(), read->end());
              walk(*k, inside);
            }
            otherwise = true;
          }
        };
    walk(fn, {});
  }
  const auto it = slot->second.find(ret);
  if (it == slot->second.end() || mostCallersTest(fn.declId))
    return nullptr;
  return &it->second;
}

bool WrapperFacts::mostCallersTest(int declId) {
  if (!callers_)
    countCallers();
  const auto it = callers_->find(declId);
  return it != callers_->end() && it->second.tested >= 2 &&
         2 * it->second.tested > it->second.calls;
}

void WrapperFacts::countCallers() {
  callers_.emplace();
  if (!tu_)
    return;
  for (const ir::Node* fn : ir::collectFunctions(*tu_)) {
    std::map<const ir::Node*, int> assigned; // call → the variable it is kept in
    std::set<const ir::Node*> found, asked;  // calls; calls tested directly
    std::set<int> askedVars;
    const std::function<void(const ir::Node*)> ask = [&](const ir::Node* e) {
      e = bare(e);
      if (!e)
        return;
      if (e->kind == K::DeclRef) {
        askedVars.insert(e->declId);
      } else if (e->kind == K::Call) {
        asked.insert(e);
      } else if (e->kind == K::Binary && e->opSpelling == "=" && e->kids.size() == 2) {
        ask(e->kids[0]);
        ask(e->kids[1]);
      }
    };
    visit(*fn, [&](const ir::Node& n) {
      if (const ir::Node* callee = calleeOf(n); callee && callee->declId >= 0) {
        // A constant argument answers the condition at the call.
        const bool constant = std::any_of(n.kids.begin() + 1, n.kids.end(), [](const ir::Node* a) {
          const ir::Node* s = bare(a);
          return a && (ir::isNullConstant(a) || (s && s->kind == K::IntegerLiteral));
        });
        if (!constant)
          found.insert(&n);
      }
      if (const ir::Node* cond = conditionOf(n))
        ask(cond);
      if (n.kind == K::Unary && n.opSpelling == "!" && !n.kids.empty())
        ask(n.kids.front());
      if (n.kind == K::Binary && n.kids.size() == 2) {
        if (n.opSpelling == "&&" || n.opSpelling == "||") {
          ask(n.kids[0]);
          ask(n.kids[1]);
        } else if (n.opSpelling == "==" || n.opSpelling == "!=") {
          if (isZeroOrNull(n.kids[0]))
            ask(n.kids[1]);
          if (isZeroOrNull(n.kids[1]))
            ask(n.kids[0]);
        } else if (n.opSpelling == "=") {
          const ir::Node* to = bare(n.kids[0]);
          const ir::Node* from = bare(n.kids[1]);
          if (to && from && to->kind == K::DeclRef && from->kind == K::Call)
            assigned[from] = to->declId;
        }
      }
      if (n.kind == K::Var && n.declId >= 0 && !n.kids.empty()) {
        const ir::Node* from = bare(n.kids.back());
        if (from && from->kind == K::Call)
          assigned[from] = n.declId;
      }
    });
    for (const ir::Node* call : found) {
      Callers& c = (*callers_)[calleeOf(*call)->declId];
      ++c.calls;
      const auto kept = assigned.find(call);
      if (asked.count(call) || (kept != assigned.end() && askedVars.count(kept->second)))
        ++c.tested;
    }
  }
}

int memberOfElement(const ir::Node* access) {
  const ir::Node* n = bare(access);
  if (!n || n->kids.empty() ||
      !(n->kind == K::ArraySubscript || (n->kind == K::Unary && n->opSpelling == "*")))
    return -1;
  n = n->kids.front();
  for (int depth = 0; n && depth < 8; ++depth) {
    n = bare(n);
    if (!n)
      return -1;
    if (n->kind == K::MemberRef)
      return n->declId;
    if (n->kids.empty())
      return -1;
    const bool sum = n->kind == K::Binary && (n->opSpelling == "+" || n->opSpelling == "-");
    const bool step = n->kind == K::Unary && (n->opSpelling == "++" || n->opSpelling == "--");
    if (n->kind == K::Cast)
      n = n->kids.back();
    else if (sum || step)
      n = n->kids.front();
    else
      return -1;
  }
  return -1;
}

const WrapperFacts::Uses& WrapperFacts::uses() {
  if (uses_)
    return *uses_;
  uses_.emplace();
  if (!tu_)
    return *uses_;
  Uses& u = *uses_;
  for (const ir::Node* fn : ir::collectFunctions(*tu_)) {
    if (!fn || fn->isSystemHeader)
      continue;
    if (fn->declId >= 0 && hasBody(*fn))
      u.defined.insert(fn->declId);
    // place → the calls it was set from, on any way here, and not yet used
    std::map<std::string, std::vector<const ir::Node*>> holds;
    std::set<const ir::Node*> found, tested;
    const std::function<void(const ir::Node*)> ask = [&](const ir::Node* e) {
      e = bare(e);
      if (!e)
        return;
      if (e->kind == K::MemberRef && e->declId >= 0)
        u.tests[e->declId].insert(fn);
      if (e->kind == K::Call) {
        tested.insert(e);
      } else if (e->kind == K::Binary && e->opSpelling == "=" && e->kids.size() == 2) {
        ask(e->kids[0]);
        ask(e->kids[1]);
      } else if (const auto it = holds.find(exprText(e)); it != holds.end()) {
        tested.insert(it->second.begin(), it->second.end());
      }
    };
    visit(*fn, [&](const ir::Node& n) {
      if (const ir::Node* callee = calleeOf(n);
          callee && callee->kind == K::DeclRef && callee->declId >= 0) {
        found.insert(&n);
        if (n.type && n.type->canonicalKind == ir::Type::Kind::Pointer)
          u.pointers.insert(callee->declId);
      } else if (n.kind == K::Call && !n.kids.empty()) {
        const ir::Node* through = bare(n.kids.front());
        if (through && through->kind == K::Unary && through->opSpelling == "*" &&
            !through->kids.empty())
          through = bare(through->kids.front());
        if (through && through->kind == K::MemberRef && through->declId >= 0 &&
            !through->name.empty())
          u.calls[through->declId].insert(fn);
      }
      if (const ir::Node* cond = conditionOf(n))
        ask(cond);
      // Dereferenced: a later test is not of what was there.
      const bool through =
          (n.kind == K::MemberRef && !n.kids.empty() && n.kids.front() && n.kids.front()->type &&
           n.kids.front()->type->canonicalKind == ir::Type::Kind::Pointer) ||
          (n.kind == K::Unary && n.opSpelling == "*" && !n.kids.empty());
      if (through)
        holds.erase(exprText(bare(n.kids.front())));
      if (n.kind == K::Unary && n.opSpelling == "!" && !n.kids.empty())
        ask(n.kids.front());
      if (n.kind == K::Binary && n.kids.size() == 2) {
        if (n.opSpelling == "&&" || n.opSpelling == "||") {
          ask(n.kids[0]);
          ask(n.kids[1]);
        } else if (n.opSpelling == "==" || n.opSpelling == "!=") {
          if (isZeroOrNull(n.kids[0]))
            ask(n.kids[1]);
          if (isZeroOrNull(n.kids[1]))
            ask(n.kids[0]);
        } else if (n.opSpelling == "=") {
          const ir::Node* to = bare(n.kids[0]);
          const ir::Node* from = bare(n.kids[1]);
          if (const int field = memberOfElement(to); field >= 0)
            u.filled.insert(field);
          if (to && from && from->kind == K::Call)
            holds[exprText(to)].push_back(from);
          else if (to)
            holds.erase(exprText(to));
        }
      }
      if (n.kind == K::Var && n.declId >= 0 && !n.kids.empty()) {
        const ir::Node* from = bare(n.kids.back());
        if (from && from->kind == K::Call)
          holds[n.name] = {from};
      }
    });
    for (const ir::Node* call : found) {
      u.callers[calleeOf(*call)->declId].insert(fn);
      Callers& c = u.results[calleeOf(*call)->declId];
      ++c.calls;
      c.tested += tested.count(call);
    }
  }
  return u;
}

bool WrapperFacts::fillsBuffer(int field) { return field >= 0 && uses().filled.count(field) != 0; }

std::set<int> WrapperFacts::nullableByUse() {
  const Uses& u = uses();
  std::set<int> out;
  for (const auto& [decl, c] : u.results) {
    if (u.pointers.count(decl) && !u.defined.count(decl) && c.calls >= 3 && c.tested >= 2 &&
        3 * c.tested >= 2 * c.calls)
      out.insert(decl);
  }
  return out;
}

bool WrapperFacts::optionalCallback(const ir::Node& fn, int field) {
  const Uses& u = uses();
  const auto tests = u.tests.find(field);
  const auto calls = u.calls.find(field);
  if (tests == u.tests.end() || calls == u.calls.end() || tests->second.count(&fn))
    return false;
  // A function called by one that tests it may rely on that.
  if (const auto by = u.callers.find(fn.declId);
      by != u.callers.end() &&
      std::any_of(by->second.begin(), by->second.end(),
                  [&](const ir::Node* f) { return tests->second.count(f) != 0; }))
    return false;
  // Most of the code that calls it tests it first. A function that only asks
  // whether it is there (`is_decoder`) guards no call.
  size_t guarded = 0, untested = 0;
  for (const ir::Node* f : calls->second)
    ++(tests->second.count(f) ? guarded : untested);
  return guarded > 0 && guarded >= untested;
}

} // namespace kagami::engine
