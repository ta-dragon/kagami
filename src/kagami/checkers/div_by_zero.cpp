// src/kagami/checkers/div_by_zero.cpp — KGM-INT-002 implementation.

#include "checkers/div_by_zero.h"

#include "midend/range.h"

#include <map>
#include <optional>
#include <set>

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

/// Integer literal → range.
std::optional<IntRange> literalRange(const ir::Node& n) {
  if (n.intValue)
    return rangeOf(*n.intValue);
  return std::nullopt;
}

struct Ctx {
  std::map<std::string, std::optional<IntRange>> env;
  std::set<std::string> guarded; ///< symbols referenced by an enclosing cond
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
  std::string pendingTarget;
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

/// Range of an expression node (same lattice walk as KGM-INT-001).
std::optional<IntRange> exprRange(const ir::Node& n, Ctx& ctx) {
  const ir::Node* u = unwrapNode(&n);
  if (u->kind == ir::Node::Kind::DeclRef) {
    auto it = ctx.env.find(u->name);
    return it == ctx.env.end() ? std::nullopt : it->second;
  }
  if (u->kind == ir::Node::Kind::IntegerLiteral)
    return literalRange(*u);
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "-" && !u->kids.empty()) {
    auto a = exprRange(*u->kids.front(), ctx);
    if (a)
      return rangeUnary("-", *a).range;
  }
  if (u->kind == ir::Node::Kind::Binary && u->kids.size() == 2) {
    auto a = exprRange(*u->kids[0], ctx);
    auto b = exprRange(*u->kids[1], ctx);
    if (a && b)
      return rangeBinaryOp(u->opSpelling, *a, *b).range;
  }
  return std::nullopt;
}

/// Collect DeclRef names in a subtree (branch-condition guards).
void collectDeclRefs(const ir::Node& n, std::set<std::string>& out) {
  const ir::Node* u = unwrapNode(&n);
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    out.insert(u->name);
  for (ir::Node* k : u->kids) {
    if (k)
      collectDeclRefs(*k, out);
  }
}

/// Record a DIV_BY_ZERO defect at the operator.
void reportDivZero(const ir::Node& op, Ctx& ctx, bool certain, const std::string& note) {
  std::string sym = ctx.pendingTarget.empty() ? "?" : ctx.pendingTarget;
  ctx.events.push_back(makeEvent(ctx, "divzero", sym, "", op.loc));
  Defect d;
  d.checker.id = "KGM-INT-002";
  d.checker.name = "DIV_BY_ZERO";
  d.taxonomy.cwe = {369};
  d.taxonomy.standards = {{"CERT", {"INT34-C"}}};
  d.integrity = certain ? 3 : 2;
  d.impact = Impact::Medium;
  d.location.file = op.loc.file;
  d.location.line = static_cast<int>(op.loc.line);
  d.location.column = static_cast<int>(op.loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back(note);
  ctx.defects.push_back(std::move(d));
}

/// Check one binary / or % operator node.
void checkDivOp(const ir::Node& op, Ctx& ctx) {
  if (op.kind != ir::Node::Kind::Binary)
    return;
  if (op.opSpelling != "/" && op.opSpelling != "%")
    return;
  if (op.kids.size() < 2)
    return;

  auto rhsR = exprRange(*op.kids[1], ctx);
  if (rhsR) {
    if (rhsR->contains(0))
      reportDivZero(op, ctx, true, "divisor range contains 0");
    return; // range known, zero excluded (or reported)
  }
  // Untracked symbol divisor: guarded by an enclosing condition?
  const ir::Node* ru = unwrapNode(op.kids[1]);
  if (ru && ru->kind == ir::Node::Kind::DeclRef && !ru->name.empty()) {
    if (!ctx.guarded.count(ru->name))
      reportDivZero(op, ctx, false, "divisor may be zero (no guard)");
  }
  // Else: untracked expression divisor → v0 skips.
}

/// Check operators inside an expression subtree (no env updates).
void walk(const ir::Node& n, Ctx& ctx);

void checkOpTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.env.erase(r->name); // the lambda may write it
  }
  if (n.kind == ir::Node::Kind::Conditional) {
    walk(n, ctx); // arms see the facts of the condition
    return;
  }
  if (n.kind == ir::Node::Kind::Binary && !n.kids.empty()) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    bool plainAssignLhs = isAssign && lu && lu->kind == ir::Node::Kind::DeclRef;
    if (!plainAssignLhs) {
      for (ir::Node* k : n.kids) {
        if (k)
          checkOpTree(*k, ctx);
      }
      checkDivOp(n, ctx);
      return;
    }
  }
  for (ir::Node* k : n.kids) {
    if (k)
      checkOpTree(*k, ctx);
  }
}

/// Statement walk with range tracking + branch-guard propagation.
void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    checkOpTree(n, ctx);
    return;
  }
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    const ir::Node* init = n.kids.front();
    ctx.pendingTarget = n.name;
    checkOpTree(*init, ctx);
    ctx.env[n.name] = exprRange(*init, ctx);
    ctx.events.push_back(makeEvent(ctx, "assign", n.name, "", init->loc));
    ctx.pendingTarget.clear();
    return;
  }
  if (n.kind == ir::Node::Kind::Binary && !n.kids.empty()) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && n.kids.size() >= 2) {
      ctx.pendingTarget = lu->name;
      checkOpTree(*n.kids[1], ctx);
      std::string base = n.opSpelling;
      if (base.size() >= 2 && base[1] == '=')
        base.pop_back();
      auto it = ctx.env.find(lu->name);
      auto rhs = exprRange(*n.kids[1], ctx);
      if (it != ctx.env.end() && it->second && rhs)
        ctx.env[lu->name] = rangeBinaryOp(base, *it->second, *rhs).range;
      else
        ctx.env[lu->name] = std::nullopt;
      ctx.events.push_back(makeEvent(ctx, "assign", lu->name, "", n.kids[1]->loc));
      ctx.pendingTarget.clear();
      return;
    }
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));
  }
  if ((n.kind == ir::Node::Kind::If || n.kind == ir::Node::Kind::Conditional) &&
      n.kids.size() >= 2) {
    // Branch-guard context (T-21): symbols referenced by the condition
    // guard divisions inside the branch subtrees.
    if (n.kind == ir::Node::Kind::Conditional)
      checkOpTree(*n.kids[0], ctx);
    std::set<std::string> condNames;
    collectDeclRefs(*n.kids[0], condNames);
    for (size_t i = 1; i < n.kids.size(); ++i) {
      auto saved = ctx.guarded;
      for (const std::string& s : condNames)
        ctx.guarded.insert(s);
      walk(*n.kids[i], ctx);
      ctx.guarded = saved;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

DivByZeroChecker::DivByZeroChecker() {
  meta_.id = "KGM-INT-002";
  meta_.name = "DIV_BY_ZERO";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DivByZeroChecker::analyzeFunction(const ir::Node& fn,
                                                      AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.env[k->name] = std::nullopt;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers