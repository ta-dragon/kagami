// src/kagami/checkers/null_returns.cpp — KGM-NUL-002 implementation.

#include "checkers/null_returns.h"

#include <map>
#include <optional>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

/// Two-value taint lattice: Clean / Tainted (may be null).
enum class Taint { Clean, Tainted };

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, Taint> ptrs;
  const std::set<std::string>* nullFns;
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

Taint taintOf(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? Taint::Clean : it->second;
}

/// Taint produced by an RHS expression.
Taint taintOfRhs(const ir::Node& rhs, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (u->kind == ir::Node::Kind::Call) {
    for (ir::Node* k : u->kids) {
      const ir::Node* c = unwrapNode(k);
      if (c && c->kind == ir::Node::Kind::DeclRef) {
        if (ctx.nullFns->count(c->name))
          return Taint::Tainted;
        break;
      }
    }
    return Taint::Clean;
  }
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return taintOf(ctx, u->name); // copy propagation
  return Taint::Clean;
}

void reportDeref(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "deref", sym, loc));
  Defect d;
  d.checker.id = "KGM-NUL-002";
  d.checker.name = "NULL_RETURNS";
  d.taxonomy.cwe = {476};
  d.taxonomy.standards = {{"CERT", {"MEM03-C"}}};
  d.integrity = 2; // callee may return null — not proven
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("pointer '" + sym + "' from a null-returning callee, unchecked");
  ctx.defects.push_back(std::move(d));
}

void checkDerefStar(const ir::Node& star, Ctx& ctx) {
  if (star.kids.empty())
    return;
  const ir::Node* base = unwrapNode(star.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef && !base->name.empty()) {
    if (taintOf(ctx, base->name) == Taint::Tainted)
      reportDeref(base->name, star.loc, ctx);
  }
}

void checkDerefMember(const ir::Node& mem, Ctx& ctx) {
  if (mem.kids.empty())
    return;
  const ir::Node* base = unwrapNode(mem.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef && !base->name.empty()) {
    if (taintOf(ctx, base->name) == Taint::Tainted)
      reportDeref(base->name, mem.loc, ctx);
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

void checkDerefTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty())
    checkDerefStar(n, ctx);
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty())
    checkDerefMember(n, ctx);
  for (ir::Node* k : n.kids) {
    if (k)
      checkDerefTree(*k, ctx);
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    const ir::Node* init = n.kids.front();
    checkDerefTree(*init, ctx);
    ctx.ptrs[n.name] = taintOfRhs(*init, ctx);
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
      checkDerefTree(n, ctx);
      if (lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        ctx.ptrs[lu->name] = taintOfRhs(*n.kids[1], ctx);
        ctx.events.push_back(makeEvent(ctx, "assign", lu->name, n.kids[1]->loc));
      }
      return;
    }
  }
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty())
    checkDerefStar(n, ctx);
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty())
    checkDerefMember(n, ctx);
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty())
    ctx.events.push_back(makeEvent(ctx, "assign", "return", n.kids.front()->loc));
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    checkDerefTree(*n.kids[0], ctx);
    std::optional<Fact> fact = extractFact(*n.kids[0]);
    auto env0 = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? Taint::Tainted : Taint::Clean;
    walk(*n.kids[1], ctx);
    auto envThen = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? Taint::Clean : Taint::Tainted;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.ptrs;

    // Merge: union of taints (tainted in any branch → tainted).
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      Taint stT = envThen.count(s) ? envThen[s] : Taint::Clean;
      Taint stE = envElse.count(s) ? envElse[s] : Taint::Clean;
      ctx.ptrs[s] =
          (stT == Taint::Tainted || stE == Taint::Tainted) ? Taint::Tainted : Taint::Clean;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

NullReturnsChecker::NullReturnsChecker() {
  meta_.id = "KGM-NUL-002";
  meta_.name = "NULL_RETURNS";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

void NullReturnsChecker::addNullReturnFunction(std::string name) {
  nullFns_.insert(std::move(name));
}

std::vector<Defect> NullReturnsChecker::analyzeFunction(const ir::Node& fn,
                                                        AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  ctx.nullFns = &nullFns_;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = Taint::Clean;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers