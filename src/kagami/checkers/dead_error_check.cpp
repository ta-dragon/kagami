// src/kagami/checkers/dead_error_check.cpp  EKGM-LOG-002
// implementation.

#include "checkers/dead_error_check.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "midend/range.h"

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;
using namespace kagami::midend;

enum class PState { Unknown, Null, NonNull };
enum class Eval { Unknown, AlwaysTrue, AlwaysFalse };

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, PState> ptrs;     ///< symbol ↁEpointer state
  std::map<std::string, IntRange> ranges; ///< symbol ↁEinteger range
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
};

DefectEvent makeEvent(Ctx& ctx, const std::string& kind, const std::string& symbol,
                      const std::string& value, const ir::SourceLocation& loc) {
  DefectEvent e;
  e.seq = ctx.seq++;
  e.kind = kind;
  e.symbol = symbol;
  e.value = value;
  e.hasTaken = false;
  e.taken = false;
  e.loc.file = loc.file;
  e.loc.line = static_cast<int>(loc.line);
  e.loc.column = static_cast<int>(loc.col);
  return e;
}

PState stateOf(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? PState::Unknown : it->second;
}

/// Pointer state produced by an RHS expression (T-25 scheme).
PState ptrStateOf(const ir::Node& rhs, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (u->kind == ir::Node::Kind::IntegerLiteral) {
    if (u->intValue && *u->intValue == 0)
      return PState::Null;
    return PState::Unknown;
  }
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "&")
    return PState::NonNull;
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return stateOf(ctx, u->name);
  if (u->kind == ir::Node::Kind::Call) {
    for (ir::Node* k : u->kids) {
      const ir::Node* c = unwrapNode(k);
      if (c && c->kind == ir::Node::Kind::DeclRef) {
        if (c->name == "malloc" || c->name == "calloc" || c->name == "realloc")
          return PState::NonNull;
        break;
      }
    }
  }
  return PState::Unknown;
}

/// Range of an integer expression (nullopt: untracked; T-31 scheme).
std::optional<IntRange> exprRange(const ir::Node& n, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&n);
  if (u->kind == ir::Node::Kind::IntegerLiteral && u->intValue)
    return rangeOf(*u->intValue);
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty()) {
    auto it = ctx.ranges.find(u->name);
    return it == ctx.ranges.end() ? std::nullopt : std::optional<IntRange>(it->second);
  }
  if (u->kind == ir::Node::Kind::Binary && u->kids.size() == 2) {
    auto a = exprRange(*u->kids[0], ctx);
    auto b = exprRange(*u->kids[1], ctx);
    if (a && b)
      return rangeBinaryOp(u->opSpelling, *a, *b).range;
    return std::nullopt;
  }
  if (u->kind == ir::Node::Kind::Unary && !u->kids.empty() &&
      (u->opSpelling == "-" || u->opSpelling == "+" || u->opSpelling == "~")) {
    auto a = exprRange(*u->kids.front(), ctx);
    if (a)
      return rangeUnary(u->opSpelling, *a).range;
  }
  return std::nullopt;
}

/// Constant value: literal (unary minus included) or tracked
/// singleton.
std::optional<long long> constantOf(const ir::Node& n, const Ctx& ctx) {
  if (n.kind == ir::Node::Kind::IntegerLiteral && n.intValue)
    return *n.intValue;
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "-" && !n.kids.empty()) {
    const ir::Node* inner = unwrapNode(n.kids.front());
    if (inner && inner->kind == ir::Node::Kind::IntegerLiteral && inner->intValue)
      return -(*inner->intValue);
  }
  if (n.kind == ir::Node::Kind::DeclRef && !n.name.empty()) {
    auto it = ctx.ranges.find(n.name);
    if (it != ctx.ranges.end() && !it->second.isEmpty() && it->second.lo == it->second.hi)
      return it->second.lo;
  }
  return std::nullopt;
}

/// Evaluate a comparison over a whole range.
Eval evalIntCmp(const std::string& op, const IntRange& r, long long c) {
  if (op == "<") {
    if (r.hi < c)
      return Eval::AlwaysTrue;
    if (r.lo >= c)
      return Eval::AlwaysFalse;
  } else if (op == "<=") {
    if (r.hi <= c)
      return Eval::AlwaysTrue;
    if (r.lo > c)
      return Eval::AlwaysFalse;
  } else if (op == ">") {
    if (r.lo > c)
      return Eval::AlwaysTrue;
    if (r.hi <= c)
      return Eval::AlwaysFalse;
  } else if (op == ">=") {
    if (r.lo >= c)
      return Eval::AlwaysTrue;
    if (r.hi < c)
      return Eval::AlwaysFalse;
  } else if (op == "==") {
    if (r.lo == r.hi && r.lo == c)
      return Eval::AlwaysTrue;
    if (c < r.lo || c > r.hi)
      return Eval::AlwaysFalse;
  } else if (op == "!=") {
    if (c < r.lo || c > r.hi)
      return Eval::AlwaysTrue;
    if (r.lo == r.hi && r.lo == c)
      return Eval::AlwaysFalse;
  }
  return Eval::Unknown;
}

struct CondFact {
  std::string sym;
  Eval eval = Eval::Unknown;
  bool viaPointer = false;
  PState pstate = PState::Unknown;
  std::string rangeText;
};

/// Evaluate an If condition in the current environment.
std::optional<CondFact> evalCond(const ir::Node& cond, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&cond);

  // Bare DeclRef truthiness.
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty()) {
    PState ps = stateOf(ctx, u->name);
    if (ps == PState::NonNull)
      return CondFact{u->name, Eval::AlwaysTrue, true, ps, ""};
    if (ps == PState::Null)
      return CondFact{u->name, Eval::AlwaysFalse, true, ps, ""};
    auto r = exprRange(*u, ctx);
    if (r && !r->isEmpty()) {
      if (r->lo != 0 && r->hi != 0)
        return CondFact{u->name, Eval::AlwaysTrue, false, PState::Unknown, r->toString()};
      if (r->lo == 0 && r->hi == 0)
        return CondFact{u->name, Eval::AlwaysFalse, false, PState::Unknown, r->toString()};
    }
    return std::nullopt;
  }

  // !p.
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "!" && !u->kids.empty()) {
    const ir::Node* inner = unwrapNode(u->kids.front());
    if (inner && inner->kind == ir::Node::Kind::DeclRef && !inner->name.empty()) {
      PState ps = stateOf(ctx, inner->name);
      if (ps == PState::NonNull)
        return CondFact{inner->name, Eval::AlwaysFalse, true, ps, ""};
      if (ps == PState::Null)
        return CondFact{inner->name, Eval::AlwaysTrue, true, ps, ""};
    }
    return std::nullopt;
  }

  // Binary comparisons.
  if (u->kind == ir::Node::Kind::Binary && u->kids.size() == 2) {
    const ir::Node* a = unwrapNode(u->kids[0]);
    const ir::Node* b = unwrapNode(u->kids[1]);
    if (!a || !b)
      return std::nullopt;

    bool aRef = a->kind == ir::Node::Kind::DeclRef && !a->name.empty();
    bool bRef = b->kind == ir::Node::Kind::DeclRef && !b->name.empty();

    // Pointer-vs-zero shapes (`p == 0`, `p != 0`, swapped).
    auto zeroLit = [](const ir::Node* n) {
      return n->kind == ir::Node::Kind::IntegerLiteral && n->intValue && *n->intValue == 0;
    };
    if (aRef && (zeroLit(b) || zeroLit(a)) && (u->opSpelling == "==" || u->opSpelling == "!=")) {
      // The pointer side is the non-zero operand.
      const ir::Node* p = nullptr;
      if (aRef && !zeroLit(a))
        p = a;
      else if (bRef && !zeroLit(b))
        p = b;
      if (p && !p->name.empty()) {
        PState ps = stateOf(ctx, p->name);
        if (ps == PState::Null || ps == PState::NonNull) {
          bool eq = u->opSpelling == "==";
          // `p == 0`: Null ↁEtrue. `p != 0`: NonNull ↁEtrue.
          bool holds = (eq && ps == PState::Null) || (!eq && ps == PState::NonNull);
          Eval ev = holds ? Eval::AlwaysTrue : Eval::AlwaysFalse;
          return CondFact{p->name, ev, true, ps, ""};
        }
      }
    }

    // Int-vs-constant shapes (both operand orders).
    for (int swap = 0; swap < 2; ++swap) {
      const ir::Node* x = swap ? b : a;
      const ir::Node* c = swap ? a : b;
      if (!(x->kind == ir::Node::Kind::DeclRef && !x->name.empty()))
        continue;
      auto cv = constantOf(*c, ctx);
      if (!cv)
        continue;
      auto r = exprRange(*x, ctx);
      if (!r || r->isEmpty())
        continue;
      std::string op = u->opSpelling;
      if (swap && op == "<")
        op = ">";
      else if (swap && op == "<=")
        op = ">=";
      else if (swap && op == ">")
        op = "<";
      else if (swap && op == ">=")
        op = "<=";
      // == / != are symmetric.
      Eval ev = evalIntCmp(op, *r, *cv);
      if (ev != Eval::Unknown)
        return CondFact{x->name, ev, false, PState::Unknown, r->toString()};
    }
  }
  return std::nullopt;
}

void reportDeadCheck(const CondFact& f, const ir::SourceLocation& loc, Ctx& ctx) {
  bool alwaysTrue = f.eval == Eval::AlwaysTrue;
  ctx.events.push_back(
      makeEvent(ctx, "deadcheck", f.sym, alwaysTrue ? "always true" : "always false", loc));
  Defect d;
  d.checker.id = "KGM-LOG-002";
  d.checker.name = "DEAD_ERROR_CHECK";
  d.taxonomy.cwe = {alwaysTrue ? 570 : 571};
  d.integrity = 3; // lattice proof
  d.impact = Impact::Low;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  std::string basis =
      f.viaPointer ? (f.pstate == PState::Null ? "pointer state: null" : "pointer state: non-null")
                   : ("range " + f.rangeText);
  d.notes.push_back("error check on '" + f.sym + "' is " +
                    (alwaysTrue ? "always true" : "always false") + " (" + basis + ")");
  ctx.defects.push_back(std::move(d));
}

struct Fact {
  std::string sym;
  bool thenIsNull = false;
};

/// Branch fact for state propagation (T-22 scheme).
std::optional<Fact> extractFact(const ir::Node& cond) {
  const ir::Node* u = unwrapNode(&cond);
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return Fact{u->name, false};
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "!") {
    if (!u->kids.empty()) {
      const ir::Node* b = unwrapNode(u->kids.front());
      if (b && b->kind == ir::Node::Kind::DeclRef && !b->name.empty())
        return Fact{b->name, true};
    }
    return std::nullopt;
  }
  if (u->kind == ir::Node::Kind::Binary && (u->opSpelling == "==" || u->opSpelling == "!=") &&
      u->kids.size() == 2) {
    const ir::Node* a = unwrapNode(u->kids[0]);
    const ir::Node* b = unwrapNode(u->kids[1]);
    const ir::Node* ptr = nullptr;
    bool aZero = a && a->kind == ir::Node::Kind::IntegerLiteral && a->intValue && *a->intValue == 0;
    bool bZero = b && b->kind == ir::Node::Kind::IntegerLiteral && b->intValue && *b->intValue == 0;
    if (a && a->kind == ir::Node::Kind::DeclRef && bZero)
      ptr = a;
    else if (b && b->kind == ir::Node::Kind::DeclRef && aZero)
      ptr = b;
    if (ptr && !ptr->name.empty())
      return Fact{ptr->name, u->opSpelling == "=="};
  }
  return std::nullopt;
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Variable declaration.
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    ctx.ptrs[n.name] = ptrStateOf(*n.kids.front(), ctx);
    auto r = exprRange(*n.kids.front(), ctx);
    if (r)
      ctx.ranges[n.name] = *r;
    ctx.events.push_back(makeEvent(ctx, "assign", n.name, "", n.kids.front()->loc));
    return;
  }
  // Assignment.
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
      auto r = exprRange(*n.kids[1], ctx);
      if (n.opSpelling == "=") {
        ctx.ptrs[lu->name] = ptrStateOf(*n.kids[1], ctx);
        if (r)
          ctx.ranges[lu->name] = *r;
      } else {
        // Compound: ranges only (v0).
        auto cur = exprRange(*lu, ctx);
        if (cur && r)
          ctx.ranges[lu->name] = rangeBinaryOp(n.opSpelling.substr(0, 1), *cur, *r).range;
      }
      ctx.events.push_back(makeEvent(ctx, "assign", lu->name, "", n.kids[1]->loc));
      return;
    }
  }
  // Inc/dec: range ±1 (v0: assumed step 1).
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    const ir::Node* operand = unwrapNode(n.kids.front());
    if (operand && operand->kind == ir::Node::Kind::DeclRef && !operand->name.empty()) {
      auto cur = exprRange(*operand, ctx);
      if (cur) {
        IntRange step = rangeOf(n.opSpelling == "++" ? 1 : -1);
        RangeArith ar = n.opSpelling == "++" ? rangeAdd(*cur, step) : rangeSub(*cur, step);
        ctx.ranges[operand->name] = ar.range;
      }
    }
    return;
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));
    return;
  }
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    // Dead-error-check evaluation in the CURRENT environment.
    if (auto f = evalCond(*n.kids[0], ctx)) {
      if (f->eval != Eval::Unknown)
        reportDeadCheck(*f, n.kids[0]->loc, ctx);
    }
    // Branch facts (T-22 scheme) + state propagation.
    std::optional<Fact> fact = extractFact(*n.kids[0]);
    auto env0P = ctx.ptrs;
    auto env0R = ctx.ranges;

    ctx.ptrs = env0P;
    ctx.ranges = env0R;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PState::Null : PState::NonNull;
    walk(*n.kids[1], ctx);
    auto envTP = ctx.ptrs;
    auto envTR = ctx.ranges;

    ctx.ptrs = env0P;
    ctx.ranges = env0R;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PState::NonNull : PState::Null;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envEP = ctx.ptrs;
    auto envER = ctx.ranges;

    // Merge: ptrs equal-keep/differ-Unknown; ranges join.
    std::set<std::string> syms;
    for (auto& [k, v] : env0P)
      syms.insert(k);
    for (auto& [k, v] : env0R)
      syms.insert(k);
    for (auto& [k, v] : envTP)
      syms.insert(k);
    for (auto& [k, v] : envEP)
      syms.insert(k);
    for (const std::string& s : syms) {
      bool inTP = envTP.count(s) != 0, inEP = envEP.count(s) != 0;
      PState stT = inTP ? envTP[s] : PState::Unknown;
      PState stE = inEP ? envEP[s] : PState::Unknown;
      ctx.ptrs[s] = (stT == stE) ? stT : PState::Unknown;

      bool inTR = envTR.count(s) != 0, inER = envER.count(s) != 0;
      if (inTR && inER)
        ctx.ranges[s] = joinRange(envTR[s], envER[s]);
      else if (inTR)
        ctx.ranges[s] = envTR[s];
      else if (inER)
        ctx.ranges[s] = envER[s];
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

DeadErrorCheckChecker::DeadErrorCheckChecker() {
  meta_.id = "KGM-LOG-002";
  meta_.name = "DEAD_ERROR_CHECK";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "log";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DeadErrorCheckChecker::analyzeFunction(const ir::Node& fn,
                                                           AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty()) {
      ctx.ptrs[k->name] = PState::Unknown;
    }
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers