// src/kagami/checkers/null_arith.cpp — KGM-NUL-004 implementation.

#include "checkers/null_arith.h"

#include <map>
#include <optional>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

enum class PState { Unknown, Null, NonNull };

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, PState> ptrs;
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
};

DefectEvent makeEvent(Ctx& ctx, const std::string& kind, const std::string& symbol,
                      const ir::SourceLocation& loc) {
  DefectEvent e;
  e.seq = ctx.seq++;
  e.kind = kind;
  e.symbol = symbol;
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

/// Pointer state produced by an RHS expression.
PState ptrStateOf(const ir::Node& rhs, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (ir::isNullConstant(u))
    return PState::Null;
  if (u->kind == ir::Node::Kind::New)
    return PState::NonNull;
  if (u->kind == ir::Node::Kind::IntegerLiteral) {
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

void reportArith(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "nullarith", sym, loc));
  Defect d;
  d.checker.id = "KGM-NUL-004";
  d.checker.name = "NULL_ARITH";
  d.taxonomy.cwe = {476};
  d.integrity = 3; // demonstrable null operand
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("pointer arithmetic on null pointer '" + sym + "'");
  ctx.defects.push_back(std::move(d));
}

/// Check one operand slot for a null pointer.
void checkOperand(const ir::Node& operand, const ir::SourceLocation& loc, Ctx& ctx) {
  const ir::Node* u = unwrapNode(&operand);
  if (u && u->kind == ir::Node::Kind::DeclRef && !u->name.empty()) {
    if (stateOf(ctx, u->name) == PState::Null)
      reportArith(u->name, loc, ctx);
  }
}

/// Arithmetic sites inside a subtree: Binary +/- and Unary ++/--.
void walk(const ir::Node& n, Ctx& ctx);

void checkArithTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.ptrs.erase(r->name); // the lambda may reassign it
  }
  if (n.kind == ir::Node::Kind::Conditional) {
    walk(n, ctx); // arms see the facts of the condition
    return;
  }
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() == 2 &&
      (n.opSpelling == "+" || n.opSpelling == "-")) {
    checkOperand(*n.kids[0], n.loc, ctx);
    checkOperand(*n.kids[1], n.loc, ctx);
  }
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    checkOperand(*n.kids.front(), n.loc, ctx);
  }
  for (ir::Node* k : n.kids) {
    if (k)
      checkArithTree(*k, ctx);
  }
}

struct Fact {
  std::string sym;
  bool thenIsNull = false;
};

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
    bool aZero = ir::isNullConstant(a);
    bool bZero = ir::isNullConstant(b);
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
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.ptrs.erase(r->name); // the lambda may reassign it
  }
  if (n.kind == ir::Node::Kind::Try && !n.kids.empty()) {
    // A handler starts from the state before the try and does not flow on.
    auto entry_ptrs = ctx.ptrs;
    walk(*n.kids.front(), ctx);
    auto after_ptrs = ctx.ptrs;
    for (size_t i = 1; i < n.kids.size(); ++i) {
      ctx.ptrs = entry_ptrs;
      walk(*n.kids[i], ctx);
    }
    ctx.ptrs = after_ptrs;
    return;
  }
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    const ir::Node* init = n.kids.front();
    checkArithTree(*init, ctx);
    ctx.ptrs[n.name] = ptrStateOf(*init, ctx);
    ctx.events.push_back(makeEvent(ctx, "assign", n.name, init->loc));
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
    if (isAssign && lu && n.kids.size() >= 2) {
      checkArithTree(n, ctx); // RHS arithmetic (+ compound-assign LHS)
      if (lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        ctx.ptrs[lu->name] = ptrStateOf(*n.kids[1], ctx);
        ctx.events.push_back(makeEvent(ctx, "assign", lu->name, n.kids[1]->loc));
      }
      return;
    }
    // Plain arithmetic statement (p + n used as an expression).
    checkArithTree(n, ctx);
  }
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    checkArithTree(n, ctx);
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty())
    ctx.events.push_back(makeEvent(ctx, "assign", "return", n.kids.front()->loc));
  if ((n.kind == ir::Node::Kind::If || n.kind == ir::Node::Kind::Conditional) &&
      n.kids.size() >= 2) {
    checkArithTree(*n.kids[0], ctx);
    std::optional<Fact> fact = extractFact(*n.kids[0]);
    auto env0 = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PState::Null : PState::NonNull;
    walk(*n.kids[1], ctx);
    auto envThen = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PState::NonNull : PState::Null;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.ptrs;

    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      PState stT = envThen.count(s) ? envThen[s] : PState::Unknown;
      PState stE = envElse.count(s) ? envElse[s] : PState::Unknown;
      ctx.ptrs[s] = (stT == stE) ? stT : PState::Unknown;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

NullArithChecker::NullArithChecker() {
  meta_.id = "KGM-NUL-004";
  meta_.name = "NULL_ARITH";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

std::vector<Defect> NullArithChecker::analyzeFunction(const ir::Node& fn,
                                                      AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = PState::Unknown;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers