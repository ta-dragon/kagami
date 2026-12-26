// src/kagami/checkers/int_overflow.cpp  EKGM-INT-001 implementation.

#include "checkers/int_overflow.h"

#include "midend/range.h"

#include <map>
#include <optional>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;
using namespace kagami::midend;

/// Integer literal ↁErange (IR carries intValue).
std::optional<IntRange> literalRange(const ir::Node& n) {
  if (n.intValue)
    return rangeOf(*n.intValue);
  return std::nullopt;
}

/// Resolve a DeclRef to its tracked range.
const std::optional<IntRange>* lookup(const std::map<std::string, std::optional<IntRange>>& env,
                                      const std::string& name) {
  auto it = env.find(name);
  return it == env.end() ? nullptr : &it->second;
}

struct Ctx {
  std::map<std::string, std::optional<IntRange>> env;
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
  std::string pendingTarget; ///< assignment target under inspection
};

void checkOpTree(const ir::Node& n, Ctx& ctx);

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

/// Range of an expression node (DeclRef ↁEenv, literal ↁErange,
/// unary/binary ↁElattice arithmetic). nullopt when untracked.
std::optional<IntRange> exprRange(const ir::Node& n, Ctx& ctx) {
  const ir::Node* u = &n;
  while ((u->kind == ir::Node::Kind::ParenExpr || u->kind == ir::Node::Kind::Unexposed) &&
         u->kids.size() == 1 && u->kids.front()) {
    u = u->kids.front();
  }
  if (u->kind == ir::Node::Kind::DeclRef) {
    const auto* r = lookup(ctx.env, u->name);
    return r ? *r : std::nullopt;
  }
  if (u->kind == ir::Node::Kind::IntegerLiteral)
    return literalRange(*u);
  if (u->kind == ir::Node::Kind::Unary && !u->kids.empty()) {
    if (u->opSpelling == "-") {
      auto a = exprRange(*u->kids.front(), ctx);
      if (a)
        return rangeUnary("-", *a).range;
    }
    return std::nullopt;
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

/// Check one operator node for demonstrable overflow; on hit, record
/// the overflow event + defect and return true.
bool checkOp(const ir::Node& op, Ctx& ctx) {
  if (op.kids.size() < (op.kind == ir::Node::Kind::Unary ? 1u : 2u))
    return false;
  RangeArith r;
  if (op.kind == ir::Node::Kind::Unary) {
    if (op.opSpelling != "-")
      return false;
    auto a = exprRange(*op.kids[0], ctx);
    if (!a)
      return false;
    r = rangeUnary("-", *a);
  } else {
    auto a = exprRange(*op.kids[0], ctx);
    auto b = exprRange(*op.kids[1], ctx);
    if (!a || !b)
      return false;
    r = rangeBinaryOp(op.opSpelling, *a, *b);
  }
  if (!r.overflow)
    return false;

  std::string sym;
  std::string val = r.range.toString();
  // Enclosing assignment target, when available (filled by caller
  // context via ctx.pendingTarget  Eset before checkOp).
  sym = ctx.pendingTarget.empty() ? "?" : ctx.pendingTarget;

  ctx.events.push_back(makeEvent(ctx, "overflow", sym, val, op.loc));
  Defect d;
  d.checker.id = "KGM-INT-001";
  d.checker.name = "INTEGER_OVERFLOW";
  d.taxonomy.cwe = {190};
  d.taxonomy.standards = {{"CERT", {"INT33-C"}}, {"MISRA C++", {"0-1-1"}}, {"MISRA C", {"10.8"}}};
  d.integrity = 3; // constant-range demonstration, no path conditions
  d.impact = Impact::Medium;
  d.location.file = op.loc.file;
  d.location.line = static_cast<int>(op.loc.line);
  d.location.column = static_cast<int>(op.loc.col);
  d.function = ctx.fn->name;
  d.events = ctx.events; // snapshot so far (return event appended later)
  d.notes.push_back("demonstrable signed overflow: " + val);
  ctx.defects.push_back(std::move(d));
  return true;
}

/// Walk statements in order; track ranges; check operators.
void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    const ir::Node* init = n.kids.front();
    ctx.pendingTarget = n.name;
    checkOpTree(*init, ctx); // check operators inside the initializer
    ctx.env[n.name] = exprRange(*init, ctx);
    ctx.events.push_back(makeEvent(ctx, "assign", n.name, "", init->loc));
    ctx.pendingTarget.clear();
    return; // initializer children were checked via checkOpTree
  }
  if ((n.kind == ir::Node::Kind::Binary || n.kind == ir::Node::Kind::Unary) && !n.kids.empty()) {
    const ir::Node* lhs = n.kids[0];
    // Unwrap transparent wrappers for the LHS test.
    const ir::Node* lu = lhs;
    while ((lu->kind == ir::Node::Kind::ParenExpr || lu->kind == ir::Node::Kind::Unexposed) &&
           lu->kids.size() == 1 && lu->kids.front()) {
      lu = lu->kids.front();
    }
    bool assign = false;
    if (n.kind == ir::Node::Kind::Binary) {
      static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%="};
      for (const char* o : kOps) {
        if (n.opSpelling == o) {
          assign = true;
          break;
        }
      }
    }
    if (assign && lu && lu->kind == ir::Node::Kind::DeclRef && n.kids.size() >= 2) {
      ctx.pendingTarget = lu->name;
      checkOpTree(*n.kids[1], ctx);
      // Compound assign: recompute from the updated env (base op).
      std::string base = n.opSpelling;
      if (base.size() >= 2 && base[1] == '=')
        base.pop_back();
      const auto* cur = lookup(ctx.env, lu->name);
      auto rhs = exprRange(*n.kids[1], ctx);
      if (cur && *cur && rhs)
        ctx.env[lu->name] = rangeBinaryOp(base, **cur, *rhs).range;
      else
        ctx.env[lu->name] = std::nullopt;
      ctx.events.push_back(makeEvent(ctx, "assign", lu->name, "", n.kids[1]->loc));
      ctx.pendingTarget.clear();
      return;
    }
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));
    // Fall through to children (harmless: no side effects).
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

/// Check operators inside an expression subtree (no env updates).
void checkOpTree(const ir::Node& n, Ctx& ctx) {
  if ((n.kind == ir::Node::Kind::Binary || n.kind == ir::Node::Kind::Unary) && !n.kids.empty()) {
    const ir::Node* lu = n.kids[0];
    while ((lu->kind == ir::Node::Kind::ParenExpr || lu->kind == ir::Node::Kind::Unexposed) &&
           lu->kids.size() == 1 && lu->kids.front()) {
      lu = lu->kids.front();
    }
    bool isAssign = false;
    if (n.kind == ir::Node::Kind::Binary) {
      static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%="};
      for (const char* o : kOps) {
        if (n.opSpelling == o) {
          isAssign = true;
          break;
        }
      }
    }
    bool isPlainAssignLhs = isAssign && lu && lu->kind == ir::Node::Kind::DeclRef;
    if (!isPlainAssignLhs) {
      // A genuine operator: check it (nested first, then this).
      for (ir::Node* k : n.kids) {
        if (k)
          checkOpTree(*k, ctx);
      }
      checkOp(n, ctx);
      return;
    }
  }
  for (ir::Node* k : n.kids) {
    if (k)
      checkOpTree(*k, ctx);
  }
}

} // namespace

std::vector<Defect> IntOverflowChecker::analyzeFunction(const ir::Node& fn,
                                                        AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  // Parameters: no range (conservative).
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.env[k->name] = std::nullopt;
  }
  walk(fn, ctx);

  // Defect events: the full walk trace (v0: path trace = the whole
  // statement-order walk; per-defect truncation lands with fingerprints,
  // T-50).
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

IntOverflowChecker::IntOverflowChecker() {
  meta_.id = "KGM-INT-001";
  meta_.name = "INTEGER_OVERFLOW";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

} // namespace kagami::checkers