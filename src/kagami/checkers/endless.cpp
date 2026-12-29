// src/kagami/checkers/endless.cpp
//
// INFINITE_LOOP. A loop with a literal or constant condition is meant to be
// endless (`for (;;)`, `while (1)`) and is left alone. Otherwise the loop is
// reported only when it has no way out (break, return, goto, throw, a call
// that never returns) and its condition provably stays true: it reads private
// locals only, and the loop never changes them, changes them away from the
// bound, or keeps them inside a range that satisfies it.
//
// UNBOUNDED_RECURSION. Every path through the function calls itself, or the
// call passes its parameters on unchanged and nothing else decides the way.

#include "checkers/endless.h"

#include "midend/cfg.h"

#include "midend/int_type.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace kagami::checkers {

namespace {

using flow::K;

struct Loop {
  const ir::Node* stmt = nullptr;
  const ir::Node* init = nullptr;
  const ir::Node* cond = nullptr;
  const ir::Node* inc = nullptr;
  const ir::Node* body = nullptr;
};

Loop partsOf(const ir::Node& n) {
  Loop l;
  l.stmt = &n;
  const size_t size = n.kids.size();
  if (n.kind == K::While && size == 2) {
    l.cond = n.kids[0];
    l.body = n.kids[1];
  } else if (n.kind == K::DoWhile && size == 2) {
    l.body = n.kids[0];
    l.cond = n.kids[1];
  } else if (n.kind == K::For && size >= 1) {
    const size_t parts = size - 1;
    std::string roles = n.stringValue;
    if (roles.size() != parts) {
      // Which of fewer than three parts these are is unknown.
      roles = parts == 3 ? "icn" : "";
    }
    for (size_t i = 0; i < roles.size() && i < parts; ++i)
      (roles[i] == 'i' ? l.init : roles[i] == 'c' ? l.cond : l.inc) = n.kids[i];
    l.body = n.kids.back();
  }
  return l;
}

bool noReturnCall(const ir::Node& n) {
  if (n.kind != K::Call || n.kids.empty())
    return false;
  const ir::Node* callee = flow::stripCasts(n.kids.front());
  if (!callee)
    return false;
  if (callee->isNoReturn)
    return true;
  static const std::set<std::string> names{"exit",       "abort",        "_Exit",
                                           "_exit",      "quick_exit",   "longjmp",
                                           "siglongjmp", "pthread_exit", "__assert_fail"};
  return names.count(callee->name) != 0;
}

/// `jump` statements in `n` that belong to the loop around it.
bool jumpsOut(const ir::Node& n, K jump, bool switchCounts) {
  if (n.kind == jump)
    return true;
  if (n.kind == K::For || n.kind == K::While || n.kind == K::DoWhile || n.kind == K::ForRange ||
      (switchCounts && n.kind == K::Switch))
    return false;
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return k && jumpsOut(*k, jump, switchCounts); });
}

bool hasExit(const ir::Node& n) {
  return flow::any(n, [](const ir::Node& k) {
    return k.kind == K::Return || k.kind == K::Goto || k.kind == K::Throw || noReturnCall(k) ||
           k.kind == K::Try;
  });
}

/// The variables a condition reads, or false when it reads anything that could
/// change behind the loop's back.
bool conditionVariables(const flow::Function& fn, const ir::Node& n, std::set<int>& out) {
  switch (n.kind) {
  case K::IntegerLiteral:
  case K::CharacterLiteral:
  case K::BoolLiteral:
  case K::NullLiteral:
  case K::SizeOf:
    return true;
  case K::DeclRef:
    if (fn.constant(&n))
      return true;
    if (!fn.isPrivate(n.declId) || n.type->spelling.find("const") != std::string::npos)
      return false;
    out.insert(n.declId);
    return true;
  case K::ParenExpr:
  case K::Unexposed:
  case K::Cast:
    return n.kids.size() == 1 && conditionVariables(fn, *n.kids[0], out);
  case K::Unary:
    if (n.opSpelling != "!" && n.opSpelling != "-" && n.opSpelling != "~")
      return false;
    return n.kids.size() == 1 && conditionVariables(fn, *n.kids[0], out);
  case K::Binary:
    if (flow::isAssignment(n) || n.opSpelling == "," || n.kids.size() != 2)
      return false;
    return conditionVariables(fn, *n.kids[0], out) && conditionVariables(fn, *n.kids[1], out);
  default:
    return false;
  }
}

struct Step {
  enum class Kind { Up, Down, Wrap, Other };
  Kind kind = Kind::Other;
  long long by = 0; ///< Up/Down: amount; Wrap: largest value it can give
};

/// What one write does to its variable.
Step stepOf(const flow::Function& fn, const ir::Node& n, int declId) {
  const auto isVariable = [&](const ir::Node* k) {
    k = flow::stripCasts(k);
    return k && k->kind == K::DeclRef && k->declId == declId;
  };
  if (flow::isIncrement(n))
    return {n.opSpelling == "++" ? Step::Kind::Up : Step::Kind::Down, 1};
  if (n.kind != K::Binary || n.kids.size() != 2)
    return {};
  const auto signedStep = [](long long c, bool add) -> Step {
    if (c == 0 || c > (1 << 30) || c < -(1 << 30))
      return {};
    const bool up = (c > 0) == add;
    return {up ? Step::Kind::Up : Step::Kind::Down, c > 0 ? c : -c};
  };
  const auto wrap = [](const std::string& op, long long c) -> Step {
    if (op == "%" && c > 0)
      return {Step::Kind::Wrap, c - 1};
    if (op == "&" && c >= 0)
      return {Step::Kind::Wrap, c};
    return {};
  };
  const std::string& op = n.opSpelling;
  const auto rhs = fn.constant(n.kids[1]);
  if ((op == "+=" || op == "-=") && rhs)
    return signedStep(*rhs, op == "+=");
  if ((op == "%=" || op == "&=") && rhs)
    return wrap(op.substr(0, 1), *rhs);
  if (op != "=")
    return {};
  const ir::Node* v = flow::stripCasts(n.kids[1]);
  if (!v || v->kind != K::Binary || v->kids.size() != 2)
    return {};
  const auto left = fn.constant(v->kids[0]), right = fn.constant(v->kids[1]);
  if (v->opSpelling == "+" || v->opSpelling == "-") {
    if (isVariable(v->kids[0]) && right)
      return signedStep(*right, v->opSpelling == "+");
    if (v->opSpelling == "+" && left && isVariable(v->kids[1]))
      return signedStep(*left, true);
    return {};
  }
  if ((v->opSpelling == "%" || v->opSpelling == "&") && right) {
    // (x + c) % m with c >= 0, or x % m itself.
    const ir::Node* inner = flow::stripCasts(v->kids[0]);
    if (isVariable(inner))
      return wrap(v->opSpelling, *right);
    if (inner && inner->kind == K::Binary && inner->opSpelling == "+" && inner->kids.size() == 2) {
      const auto a = fn.constant(inner->kids[0]), b = fn.constant(inner->kids[1]);
      if ((isVariable(inner->kids[0]) && b && *b >= 0) ||
          (isVariable(inner->kids[1]) && a && *a >= 0))
        return wrap(v->opSpelling, *right);
    }
  }
  return {};
}

/// The constant `declId` holds where `loop` starts, from the statements before
/// it in the same block.
std::optional<long long> valueBefore(const flow::Function& fn, const Loop& loop, int declId) {
  const auto written = [&](const ir::Node& s) -> std::optional<long long> {
    const ir::Node* n = flow::strip(&s);
    if (n->kind == K::DeclStmt) {
      for (const ir::Node* v : n->kids) {
        if (v && v->declId == declId && !v->kids.empty())
          return fn.constant(v->kids.back());
      }
    }
    if (n->kind == K::Binary && n->opSpelling == "=" && n->kids.size() == 2) {
      const ir::Node* target = flow::strip(n->kids[0]);
      if (target && target->kind == K::DeclRef && target->declId == declId)
        return fn.constant(n->kids[1]);
    }
    return std::nullopt;
  };
  const auto mentions = [&](const ir::Node& s) {
    return flow::any(s, [&](const ir::Node& k) {
      return (k.kind == K::DeclRef || k.kind == K::Var) && k.declId == declId;
    });
  };
  if (loop.init && mentions(*loop.init))
    return written(*loop.init);
  std::optional<long long> value;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind != K::Compound)
      return;
    const auto at = std::find(n.kids.begin(), n.kids.end(), loop.stmt);
    for (auto it = at; at != n.kids.end() && it != n.kids.begin();) {
      --it;
      if (*it && mentions(**it)) {
        value = written(**it);
        break;
      }
    }
  });
  return value;
}

bool holds(long long a, const std::string& op, long long b) {
  return op == "<"    ? a < b
         : op == "<=" ? a <= b
         : op == ">"  ? a > b
         : op == ">=" ? a >= b
         : op == "==" ? a == b
                      : a != b;
}

std::string mirrored(std::string op) {
  if (!op.empty() && (op[0] == '<' || op[0] == '>'))
    op[0] = op[0] == '<' ? '>' : '<';
  return op;
}

/// Why the condition `v op bound` stays true for ever ("" when not proven).
std::string staysTrue(const flow::Function& fn, const Loop& loop,
                      const std::set<int>& conditionVars,
                      const std::vector<const ir::Node*>& writes) {
  const ir::Node* cond = flow::strip(loop.cond);
  if (!cond || cond->kind != K::Binary || !flow::isComparison(cond->opSpelling) ||
      cond->kids.size() != 2)
    return "";
  for (int side = 0; side < 2; ++side) {
    const ir::Node* v = flow::stripCasts(cond->kids[side]);
    const ir::Node* other = cond->kids[1 - side];
    if (!v || v->kind != K::DeclRef || !conditionVars.count(v->declId) || !v->type)
      continue;
    const std::string op = side == 0 ? cond->opSpelling : mirrored(cond->opSpelling);
    const auto bound = fn.constant(other);
    // Writes of the bound, if it is a variable, are not analysed.
    bool onlyMine = true;
    for (const ir::Node* w : writes) {
      const ir::Node* target = flow::strip(w->kids[0]);
      onlyMine = onlyMine && target && target->declId == v->declId;
    }
    if (!onlyMine)
      continue;
    const auto type = midend::intTypeOf(v->type);
    if (!type)
      continue;
    // The type itself cannot reach the bound.
    if (bound && v->type->bitWidth && v->type->bitWidth < 32) {
      const long long max =
          v->type->isSigned ? (1LL << (v->type->bitWidth - 1)) - 1 : (1LL << v->type->bitWidth) - 1;
      const long long min = v->type->isSigned ? -max - 1 : 0;
      if (((op == "<" && *bound > max) || (op == "<=" && *bound >= max) ||
           (op == ">=" && *bound <= min) || (op == ">" && *bound < min)))
        return "the type of '" + v->name + "' cannot pass the bound";
      continue; // narrower types wrap around
    }
    const bool wide = v->type->bitWidth >= 32;
    const bool overflows = v->type->isSigned && wide; // never wraps around
    const bool below = op == "<" || op == "<=";
    const bool above = op == ">" || op == ">=";

    std::vector<Step> steps;
    for (const ir::Node* w : writes)
      steps.push_back(stepOf(fn, *w, v->declId));
    const auto all = [&](Step::Kind k) {
      return std::all_of(steps.begin(), steps.end(), [&](const Step& s) { return s.kind == k; });
    };
    if (overflows && ((below && all(Step::Kind::Down)) || (above && all(Step::Kind::Up))))
      return "'" + v->name + "' only moves away from the bound";

    if (all(Step::Kind::Wrap) && bound) {
      const auto first = valueBefore(fn, loop, v->declId);
      if (!first || *first < 0)
        continue;
      long long top = 0;
      for (const Step& s : steps)
        top = std::max(top, s.by);
      const bool inside = op == "!=" ? (*bound < 0 || *bound > top) && *bound != *first
                                     : op != "==" && holds(*first, op, *bound) &&
                                           holds(0, op, *bound) && holds(top, op, *bound);
      if (inside)
        return "'" + v->name + "' stays within a range that satisfies the condition";
      continue;
    }

    // Steps that run exactly once per iteration add up.
    std::vector<const ir::Node*> once;
    if (loop.inc)
      once.push_back(flow::strip(loop.inc));
    if (loop.body && loop.body->kind == K::Compound) {
      for (const ir::Node* k : loop.body->kids) {
        if (k)
          once.push_back(flow::strip(k));
      }
    }
    long long net = 0;
    bool everyIteration = !loop.body || !jumpsOut(*loop.body, K::Continue, false);
    for (size_t i = 0; i < writes.size(); ++i) {
      everyIteration = everyIteration &&
                       std::find(once.begin(), once.end(), writes[i]) != once.end() &&
                       (steps[i].kind == Step::Kind::Up || steps[i].kind == Step::Kind::Down);
      net += steps[i].kind == Step::Kind::Up ? steps[i].by : -steps[i].by;
    }
    if (everyIteration && wide &&
        ((net == 0 && (below || above || op == "!=")) ||
         (overflows && ((below && net < 0) || (above && net > 0)))))
      return "the changes of '" + v->name + "' in one iteration cancel or move away";
  }
  return "";
}

} // namespace

InfiniteLoopChecker::InfiniteLoopChecker()
    : FlowChecker("KGM-LOG-010", "INFINITE_LOOP", "log", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void InfiniteLoopChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  if (fn.isOpaque() || !fn.source())
    return;
  const bool cpp = fn.tu.lang == "c++";
  const bool inTry = flow::any(fn.node, [](const ir::Node& n) { return n.kind == K::Try; });
  std::vector<const ir::Node*> loops;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind == K::For || n.kind == K::While || n.kind == K::DoWhile)
      loops.push_back(&n);
  });
  for (const ir::Node* stmt : loops) {
    const Loop loop = partsOf(*stmt);
    // A loop written by a macro is left alone.
    const char* keyword = stmt->kind == K::For ? "for" : stmt->kind == K::While ? "while" : "do";
    if (!loop.cond || !loop.body || fn.constant(loop.cond) ||
        fn.textAt(*stmt, std::strlen(keyword)) != keyword)
      continue;
    if (hasExit(*stmt) || jumpsOut(*loop.body, K::Break, true))
      continue;
    // A callee may throw out of the loop.
    if (cpp && inTry)
      continue;
    std::set<int> vars;
    if (!conditionVariables(fn, *loop.cond, vars) || vars.empty())
      continue;

    std::vector<const ir::Node*> writes;
    for (const ir::Node* part : {loop.body, loop.inc}) {
      if (!part)
        continue;
      flow::walk(*part, [&](const ir::Node& n) {
        if ((flow::isAssignment(n) || flow::isIncrement(n)) && !n.kids.empty()) {
          const ir::Node* target = flow::strip(n.kids[0]);
          if (target && target->kind == K::DeclRef && vars.count(target->declId))
            writes.push_back(&n);
        }
      });
    }
    // Something the IR does not show (`#if`, an empty macro) may leave the loop
    // or change the variables.
    unsigned end = stmt->loc.offset;
    flow::walk(*stmt, [&](const ir::Node& n) {
      if (n.loc.file == stmt->loc.file)
        end = std::max(end, n.loc.offset);
    });
    const std::string& text = *fn.source();
    size_t stop = text.find(';', end);
    stop = text.find('}', stop == std::string::npos ? end : stop);
    stop = stop == std::string::npos ? text.size() : stop;
    if (fn.between(stmt->loc.offset, static_cast<unsigned>(stop)).find("\n#") != std::string::npos)
      continue;
    bool hidden = false;
    for (const int v : vars)
      hidden = hidden || fn.hasHiddenUse(v);
    if (hidden)
      continue;

    std::string why;
    if (writes.empty()) {
      // Not a loop that is never entered.
      const ir::Node* cond = flow::strip(loop.cond);
      if (stmt->kind != K::DoWhile && cond->kind == K::Binary && cond->kids.size() == 2) {
        const ir::Node* v = flow::stripCasts(cond->kids[0]);
        const auto bound = fn.constant(cond->kids[1]);
        if (v && v->kind == K::DeclRef && bound && flow::isComparison(cond->opSpelling)) {
          const auto first = valueBefore(fn, loop, v->declId);
          if (first && !holds(*first, cond->opSpelling, *bound))
            continue;
        }
      }
      why = "nothing in the loop changes what the condition reads";
    } else {
      why = staysTrue(fn, loop, vars, writes);
    }
    if (why.empty())
      continue;
    out.push_back(defect(fn, *stmt, 835, "the loop never ends: " + why));
  }
}

namespace {

bool isSelfCall(const ir::Node& n, const ir::Node& fn) {
  if (n.kind != K::Call || n.kids.empty() || fn.declId < 0)
    return false;
  const ir::Node* callee = flow::stripCasts(n.kids.front());
  return callee && callee->kind == K::DeclRef && callee->declId == fn.declId;
}

/// Evaluating `n` always calls the function again.
bool alwaysRecurses(const ir::Node& n, const ir::Node& fn) {
  if (isSelfCall(n, fn))
    return true;
  if (n.kind == K::Lambda || n.kind == K::If || n.kind == K::For || n.kind == K::While ||
      n.kind == K::Switch || n.kind == K::Compound)
    return false; // inside a statement expression: not examined
  if (n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||"))
    return !n.kids.empty() && n.kids[0] && alwaysRecurses(*n.kids[0], fn);
  if (n.kind == K::Conditional && n.kids.size() == 3)
    return alwaysRecurses(*n.kids[0], fn) ||
           (alwaysRecurses(*n.kids[1], fn) && alwaysRecurses(*n.kids[2], fn));
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return k && alwaysRecurses(*k, fn); });
}

/// Only parameters passed by value and constants decide which way it goes.
bool readsParametersOnly(const flow::Function& fn, const ir::Node& n) {
  return !flow::any(n, [&](const ir::Node& k) {
    if (k.kind == K::Call || k.kind == K::MemberRef || k.kind == K::ArraySubscript ||
        (k.kind == K::Unary && (k.opSpelling == "*" || flow::isIncrement(k))) ||
        flow::isAssignment(k))
      return true;
    return k.kind == K::DeclRef && !fn.constant(&k) &&
           !(fn.parameters.count(k.declId) && fn.isPrivate(k.declId));
  });
}

/// The call passes every parameter on as it is, and no statement can change
/// what the next call sees.
const ir::Node* unchangedCall(const flow::Function& fn) {
  std::vector<int> params;
  for (const ir::Node* k : fn.node.kids) {
    if (k && k->kind == K::ParmVar)
      params.push_back(k->declId);
  }
  if (params.empty())
    return nullptr;
  const ir::Node* call = nullptr;
  std::set<const ir::Node*> passed; // p++ / p-- given to the call: still p
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (call || !isSelfCall(n, fn.node) || n.kids.size() != params.size() + 1)
      return;
    std::vector<const ir::Node*> postfix;
    for (size_t i = 0; i < params.size(); ++i) {
      const ir::Node* a = flow::stripCasts(n.kids[i + 1]);
      if (a && flow::isIncrement(*a) && !a->kids.empty() &&
          a->loc.offset == a->kids[0]->loc.offset) {
        postfix.push_back(a);
        a = flow::stripCasts(a->kids[0]);
      }
      if (!a || a->kind != K::DeclRef || a->declId != params[i] || !fn.isPrivate(params[i]))
        return;
    }
    call = &n;
    passed.insert(postfix.begin(), postfix.end());
  });
  if (!call)
    return nullptr;
  const bool changes = flow::any(*fn.body, [&](const ir::Node& n) {
    if ((flow::isAssignment(n) || flow::isIncrement(n)) && !passed.count(&n))
      return true;
    if ((n.kind == K::If || n.kind == K::While || n.kind == K::Switch) && n.kids.size() >= 2) {
      const ir::Node* cond = n.kind == K::If ? n.kids[0] : n.kids[n.kids.size() - 2];
      return !readsParametersOnly(fn, *cond);
    }
    if (n.kind == K::Conditional && n.kids.size() == 3)
      return !readsParametersOnly(fn, *n.kids[0]);
    if (n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||"))
      return !readsParametersOnly(fn, n);
    return n.kind == K::For || n.kind == K::DoWhile || n.kind == K::Goto || n.kind == K::Try ||
           n.kind == K::Throw || n.kind == K::Lambda;
  });
  return changes ? nullptr : call;
}

} // namespace

UnboundedRecursionChecker::UnboundedRecursionChecker()
    : FlowChecker("KGM-LOG-014", "UNBOUNDED_RECURSION", "log", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void UnboundedRecursionChecker::check(const flow::Function& fn,
                                      std::vector<analysis::Defect>& out) {
  const ir::Node* first = nullptr;
  bool dependent = false;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (!first && isSelfCall(n, fn.node))
      first = &n;
    dependent = dependent || (n.type && n.type->canonicalKind == ir::Type::Kind::Dependent);
  });
  if (!first || dependent || fn.isOpaque() || !fn.source())
    return;
  // A template may stop through another instantiation or `if constexpr`.
  if (fn.between(fn.node.loc.offset, fn.node.endOffset).find("constexpr") != std::string::npos ||
      fn.node.identity.find('<') != std::string::npos)
    return;

  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn.node));
  if (!cfg || !cfg->notes.empty() || cfg->blocks.empty())
    return;
  std::vector<bool> seen(cfg->blocks.size());
  std::vector<unsigned> todo{0};
  seen[0] = true;
  const ir::Node* recursing = nullptr;
  bool leaves = false;
  while (!todo.empty() && !leaves) {
    const midend::CfgBlock& b = cfg->blocks[todo.back()];
    todo.pop_back();
    bool again = false;
    for (const ir::Node* s : b.stmts)
      again = again || alwaysRecurses(*s, fn.node);
    again = again || (b.cond && alwaysRecurses(*b.cond, fn.node));
    if (again) {
      recursing = first;
      continue;
    }
    leaves = b.succs.empty();
    for (const midend::CfgEdge& e : b.succs) {
      if (!seen[e.target]) {
        seen[e.target] = true;
        todo.push_back(e.target);
      }
    }
  }
  if (!leaves && recursing) {
    out.push_back(defect(fn, *recursing, 674,
                         "every path through '" + fn.node.name + "' calls it again", fn.node.name));
  } else if (const ir::Node* call = unchangedCall(fn)) {
    out.push_back(defect(fn, *call, 674,
                         "the recursive call passes its arguments on unchanged, so the same "
                         "path is taken again",
                         fn.node.name));
  }
}

} // namespace kagami::checkers
