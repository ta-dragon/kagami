// src/kagami/checkers/backward_buffer_overflow.cpp — KGM-BUF-002
// implementation.

#include "checkers/backward_buffer_overflow.h"

#include <climits>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "midend/range.h"

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;
using namespace kagami::midend;

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, long long> bufLens;               ///< buffer → length
  std::map<std::string, IntRange> ranges;                 ///< symbol → range
  std::set<std::pair<std::string, std::string>> reported; ///< (buf, idx) dedup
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

/// Range of an integer expression (nullopt: untracked).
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

/// Constant value of a node when provably singleton (literal —
/// including unary minus — or tracked singleton range).
std::optional<long long> singletonOf(const ir::Node& n, const Ctx& ctx) {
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

void reportOverflow(const std::string& base, const std::string& idxName, long long len,
                    const IntRange& r, const ir::SourceLocation& loc, Ctx& ctx) {
  std::string sym = idxName.empty() ? base : idxName;
  ctx.events.push_back(makeEvent(ctx, "overflow", sym, r.toString(), loc));
  Defect d;
  d.checker.id = "KGM-BUF-002";
  d.checker.name = "BACKWARD_BUFFER_OVERFLOW";
  d.taxonomy.cwe = {787};
  d.integrity = 3; // constant-driven range proof
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("index '" + sym + "' of buffer '" + base + "' (length " + std::to_string(len) +
                    ") can go negative: reaches " + std::to_string(r.lo) + " (before the start)");
  ctx.defects.push_back(std::move(d));
}

/// Subscript sites inside a subtree: ArraySubscript with a known
/// length base and an index range reaching below zero.
void checkSubscriptTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::ArraySubscript && n.kids.size() == 2) {
    const ir::Node* base = unwrapNode(n.kids[0]);
    std::string baseName =
        (base && base->kind == ir::Node::Kind::DeclRef) ? base->name : std::string();
    auto lit = ctx.bufLens.find(baseName);
    if (lit != ctx.bufLens.end()) {
      auto r = exprRange(*n.kids[1], ctx);
      std::string idxName;
      const ir::Node* idx = unwrapNode(n.kids[1]);
      if (idx && idx->kind == ir::Node::Kind::DeclRef)
        idxName = idx->name;
      if (r && !r->isEmpty() && r->lo < 0) {
        auto key = std::make_pair(baseName, idxName);
        if (!ctx.reported.count(key)) {
          ctx.reported.insert(key);
          reportOverflow(baseName, idxName, lit->second, *r, n.loc, ctx);
        }
      }
    }
  }
  for (ir::Node* k : n.kids) {
    if (k)
      checkSubscriptTree(*k, ctx);
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Variable declaration (array length + optional initializer).
  if (n.kind == ir::Node::Kind::Var && !n.name.empty()) {
    if (n.type && n.type->arraySize)
      ctx.bufLens[n.name] = static_cast<long long>(*n.type->arraySize);
    if (!n.kids.empty()) {
      checkSubscriptTree(*n.kids.front(), ctx);
      auto r = exprRange(*n.kids.front(), ctx);
      if (r)
        ctx.ranges[n.name] = *r;
      ctx.events.push_back(
          makeEvent(ctx, "assign", n.name, r ? r->toString() : std::string(), n.kids.front()->loc));
    }
    return;
  }
  // Assignment.
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kCompound[] = {"+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    bool isPlain = n.opSpelling == "=";
    bool isCompound = false;
    for (const char* o : kCompound) {
      if (n.opSpelling == o) {
        isCompound = true;
        break;
      }
    }
    if ((isPlain || isCompound) && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
      checkSubscriptTree(*n.kids[1], ctx); // uses inside the RHS
      auto r = exprRange(*n.kids[1], ctx);
      if (isCompound) {
        auto cur = exprRange(*lu, ctx);
        if (cur && r)
          ctx.ranges[lu->name] = rangeBinaryOp(n.opSpelling.substr(0, 1), *cur, *r).range;
      } else if (r) {
        ctx.ranges[lu->name] = *r;
      }
      ctx.events.push_back(
          makeEvent(ctx, "assign", lu->name, r ? r->toString() : std::string(), n.kids[1]->loc));
      return;
    }
    if (isPlain || isCompound) {
      // `buf[i] = v` shape: the LHS carries the subscript use.
      checkSubscriptTree(n, ctx);
      return;
    }
    // Plain expression (conditions etc.): subscript uses inside.
    checkSubscriptTree(n, ctx);
    return;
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
    checkSubscriptTree(n, ctx);
    return;
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));
    checkSubscriptTree(*n.kids.front(), ctx);
    return;
  }
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    checkSubscriptTree(*n.kids[0], ctx); // subscript uses in the condition
    auto env0 = ctx.ranges;

    walk(*n.kids[1], ctx);
    auto envThen = ctx.ranges;

    ctx.ranges = env0;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.ranges;

    // Merge: join per symbol.
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      bool inT = envThen.count(s) != 0, inE = envElse.count(s) != 0;
      if (inT && inE)
        ctx.ranges[s] = joinRange(envThen[s], envElse[s]);
      else if (inT)
        ctx.ranges[s] = envThen[s];
      else if (inE)
        ctx.ranges[s] = envElse[s];
    }
    return;
  }
  if (n.kind == ir::Node::Kind::For && n.kids.size() >= 4) {
    // init.
    walk(*n.kids[0], ctx);
    long long initHi = 0;
    if (n.kids[0]->kind == ir::Node::Kind::Binary && n.kids[0]->kids.size() >= 2) {
      const ir::Node* lu = unwrapNode(n.kids[0]->kids[0]);
      if (lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        auto it = ctx.ranges.find(lu->name);
        if (it != ctx.ranges.end() && !it->second.isEmpty())
          initHi = it->second.hi;
      }
    }
    // Downward bound: `i >= C` / `i > C` (C literal or tracked
    // singleton; unary minus literals included).
    std::string idxSym;
    std::optional<long long> bound;
    bool strict = false;
    if (n.kids[1] && n.kids[1]->kind == ir::Node::Kind::Binary &&
        (n.kids[1]->opSpelling == ">=" || n.kids[1]->opSpelling == ">") &&
        n.kids[1]->kids.size() == 2) {
      const ir::Node* a = unwrapNode(n.kids[1]->kids[0]);
      const ir::Node* b = unwrapNode(n.kids[1]->kids[1]);
      if (a && b && a->kind == ir::Node::Kind::DeclRef && !a->name.empty()) {
        if (auto c = singletonOf(*b, ctx)) {
          idxSym = a->name;
          bound = *c;
          strict = n.kids[1]->opSpelling == ">";
        }
      }
    }
    if (bound && !idxSym.empty()) {
      // In-loop range [lo, initHi]: >= → [C, initHi], > → [C+1, initHi].
      long long lo = strict ? (*bound == LLONG_MIN ? LLONG_MIN : *bound + 1) : *bound;
      ctx.events.push_back(makeEvent(ctx, "bound", idxSym, std::to_string(*bound), n.kids[1]->loc));
      if (lo <= initHi)
        ctx.ranges[idxSym] = IntRange{true, lo, initHi};
      else
        ctx.ranges[idxSym] = rangeEmpty();
      walk(*n.kids[3], ctx); // body
      // Exit range: the first failing test (saturating -1).
      long long exitVal = strict ? *bound : (*bound == LLONG_MIN ? LLONG_MIN : *bound - 1);
      ctx.ranges[idxSym] = rangeOf(exitVal);
    } else {
      walk(*n.kids[3], ctx); // no known bound: generic body walk
    }
    return;
  }
  if (n.kind == ir::Node::Kind::ArraySubscript) {
    checkSubscriptTree(n, ctx);
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

BackwardBufferOverflowChecker::BackwardBufferOverflowChecker() {
  meta_.id = "KGM-BUF-002";
  meta_.name = "BACKWARD_BUFFER_OVERFLOW";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "buf";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

std::vector<Defect> BackwardBufferOverflowChecker::analyzeFunction(const ir::Node& fn,
                                                                   AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers