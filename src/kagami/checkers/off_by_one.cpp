// src/kagami/checkers/off_by_one.cpp — KGM-BUF-003 implementation.

#include "checkers/off_by_one.h"

#include <map>
#include <string>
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
  std::map<std::string, long long> bufLens; ///< buffer → length
  std::map<std::string, IntRange> ranges;   ///< symbol → range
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

/// Constant value: literal (unary minus included) or tracked
/// singleton.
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

/// Text of a node for notes (literal value or name).
std::string textOf(const ir::Node& n) {
  if (n.kind == ir::Node::Kind::IntegerLiteral && n.intValue)
    return std::to_string(*n.intValue);
  if (!n.name.empty())
    return n.name;
  return "?";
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
  return std::nullopt;
}

/// Resolved loop bound.
struct Bound {
  std::string idxSym;
  long long value = 0; ///< resolved C
  enum Shape { Bare, Plus, Minus } shape = Bare;
  long long xValue = 0;  ///< X value for ±1 shapes
  std::string xText;     ///< X text for notes
  std::string boundText; ///< full bound text ("8" / "len - 1")
};

std::optional<Bound> extractBound(const ir::Node& cond, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&cond);
  if (!u || u->kind != ir::Node::Kind::Binary || u->kids.size() != 2)
    return std::nullopt;
  if (u->opSpelling != "<" && u->opSpelling != "<=")
    return std::nullopt;
  const ir::Node* a = unwrapNode(u->kids[0]);
  const ir::Node* b = unwrapNode(u->kids[1]);
  if (!a || !b)
    return std::nullopt;
  if (a->kind != ir::Node::Kind::DeclRef || a->name.empty())
    return std::nullopt;

  Bound bd;
  bd.idxSym = a->name;
  if (auto v = singletonOf(*b, ctx)) {
    bd.value = *v;
    bd.boundText = textOf(*b);
    return bd; // Bare
  }
  // X ± 1 shapes.
  if (b->kind == ir::Node::Kind::Binary && b->kids.size() == 2 &&
      (b->opSpelling == "+" || b->opSpelling == "-")) {
    const ir::Node* x = nullptr;
    const ir::Node* one = nullptr;
    for (int i = 0; i < 2; ++i) {
      const ir::Node* k = unwrapNode(b->kids[i]);
      if (!k)
        continue;
      if (k->kind == ir::Node::Kind::IntegerLiteral && k->intValue && *k->intValue == 1) {
        one = k;
      } else {
        x = k;
      }
    }
    if (x && one) {
      if (auto xv = singletonOf(*x, ctx)) {
        bd.shape = b->opSpelling == "+" ? Bound::Plus : Bound::Minus;
        bd.xValue = *xv;
        bd.xText = textOf(*x);
        bd.value = bd.shape == Bound::Plus ? *xv + 1 : *xv - 1;
        bd.boundText = bd.xText + (bd.shape == Bound::Plus ? " + 1" : " - 1");
        return bd;
      }
    }
  }
  return std::nullopt;
}

void reportObo(const std::string& bufName, long long len, long long maxIdx, const Bound& bd,
               const std::string& op, bool tooMany, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "bound", bd.idxSym, bd.boundText, loc));
  ctx.events.push_back(makeEvent(ctx, "offbyone", bufName, tooMany ? "too many" : "too few", loc));
  Defect d;
  d.checker.id = "KGM-BUF-003";
  d.checker.name = "OFF_BY_ONE";
  d.taxonomy.cwe = {193};
  d.integrity = 3; // constant-driven bound proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("buffer '" + bufName + "' (length " + std::to_string(len) + "): loop bound i " +
                    op + " " + bd.boundText + " reaches max index " + std::to_string(maxIdx) +
                    (tooMany ? " — one iteration too many" : " — one iteration too few"));
  ctx.defects.push_back(std::move(d));
}

/// Pre-pass: collect array lengths function-wide.
void collectBufLens(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && n.type && n.type->arraySize)
    ctx.bufLens[n.name] = static_cast<long long>(*n.type->arraySize);
  for (ir::Node* k : n.kids) {
    if (k)
      collectBufLens(*k, ctx);
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Variable declaration (range init for bound resolution).
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    auto r = exprRange(*n.kids.front(), ctx);
    if (r)
      ctx.ranges[n.name] = *r;
    return;
  }
  // Assignment (range update for bound resolution).
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
      auto r = exprRange(*n.kids[1], ctx);
      if (r)
        ctx.ranges[lu->name] = *r;
      return;
    }
  }
  if (n.kind == ir::Node::Kind::For && n.kids.size() >= 4) {
    // Bound pattern analysis (in-loop ranges irrelevant here).
    if (n.kids[1]) {
      if (auto bd = extractBound(*n.kids[1], ctx)) {
        const std::string& op = n.kids[1]->opSpelling;
        long long maxIdx = (op == "<") ? bd->value - 1 : bd->value;
        for (auto& [name, len] : ctx.bufLens) {
          if (maxIdx == len) {
            reportObo(name, len, maxIdx, *bd, op, true, n.kids[1]->loc, ctx);
          } else if (maxIdx == len - 2 && bd->shape == Bound::Minus && bd->xValue == len) {
            reportObo(name, len, maxIdx, *bd, op, false, n.kids[1]->loc, ctx);
          }
        }
      }
    }
    walk(*n.kids[3], ctx); // body (nested loops etc.)
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

OffByOneChecker::OffByOneChecker() {
  meta_.id = "KGM-BUF-003";
  meta_.name = "OFF_BY_ONE";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "buf";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> OffByOneChecker::analyzeFunction(const ir::Node& fn,
                                                     AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  collectBufLens(fn, ctx);
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers