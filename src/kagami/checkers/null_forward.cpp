// src/kagami/checkers/null_forward.cpp — KGM-NUL-001 implementation.

#include "checkers/null_forward.h"

#include <map>
#include <optional>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

/// 3-value pointer lattice.
enum class PtrState { Unknown, Null, NonNull };

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, PtrState> ptrs;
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

PtrState stateOf(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? PtrState::Unknown : it->second;
}

/// Is this literal the integer 0?
bool isZeroLit(const ir::Node& n) {
  const ir::Node* u = unwrapNode(&n);
  return ir::isNullConstant(u);
}

/// Pointer state produced by an RHS expression.
PtrState ptrStateOf(const ir::Node& rhs, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (ir::isNullConstant(u))
    return PtrState::Null;
  if (u->kind == ir::Node::Kind::New)
    return PtrState::NonNull;
  if (u->kind == ir::Node::Kind::IntegerLiteral) {
    return PtrState::Unknown; // non-zero int into a pointer: odd, stay safe
  }
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "&")
    return PtrState::NonNull;
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return stateOf(ctx, u->name);
  if (u->kind == ir::Node::Kind::Call) {
    // malloc-family summaries → NonNull (v0).
    for (ir::Node* k : u->kids) {
      const ir::Node* c = unwrapNode(k);
      if (c && c->kind == ir::Node::Kind::DeclRef) {
        if (c->name == "malloc" || c->name == "calloc" || c->name == "realloc")
          return PtrState::NonNull;
        break;
      }
    }
  }
  return PtrState::Unknown;
}

/// Record a FORWARD_NULL defect at a deref site.
void reportDeref(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "deref", sym, loc));
  Defect d;
  d.checker.id = "KGM-NUL-001";
  d.checker.name = "FORWARD_NULL";
  d.taxonomy.cwe = {476};
  d.taxonomy.standards = {{"CERT", {"MEM03-C"}}};
  d.integrity = 3; // provably-null pointer at the deref (v0 lattice)
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("pointer '" + sym + "' is null at dereference");
  ctx.defects.push_back(std::move(d));
}

/// Check `*p` (deref read/write).
void checkDerefStar(const ir::Node& star, Ctx& ctx) {
  if (star.kids.empty())
    return;
  const ir::Node* base = unwrapNode(star.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef && !base->name.empty()) {
    if (stateOf(ctx, base->name) == PtrState::Null)
      reportDeref(base->name, star.loc, ctx);
  }
}

/// Check `p->f` (MemberRef base deref).
void checkDerefMember(const ir::Node& mem, Ctx& ctx) {
  if (mem.kids.empty())
    return;
  const ir::Node* base = unwrapNode(mem.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef && !base->name.empty()) {
    if (stateOf(ctx, base->name) == PtrState::Null)
      reportDeref(base->name, mem.loc, ctx);
  }
}

/// Branch fact: condition implies the pointer is (not) null in the
/// then-subtree. Returns {symbol, thenIsNull}.
struct Fact {
  std::string sym;
  bool thenIsNull = false;
};

std::optional<Fact> extractFact(const ir::Node& cond) {
  const ir::Node* u = unwrapNode(&cond);
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return Fact{u->name, false}; // if (p)
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "!") {
    if (!u->kids.empty()) {
      const ir::Node* b = unwrapNode(u->kids.front());
      if (b && b->kind == ir::Node::Kind::DeclRef && !b->name.empty())
        return Fact{b->name, true}; // if (!p)
    }
    return std::nullopt;
  }
  if (u->kind == ir::Node::Kind::Binary && (u->opSpelling == "==" || u->opSpelling == "!=") &&
      u->kids.size() == 2) {
    const ir::Node* a = unwrapNode(u->kids[0]);
    const ir::Node* b = unwrapNode(u->kids[1]);
    const ir::Node* ptr = nullptr;
    if (a && a->kind == ir::Node::Kind::DeclRef && b && isZeroLit(*b))
      ptr = a;
    else if (b && b->kind == ir::Node::Kind::DeclRef && a && isZeroLit(*a))
      ptr = b;
    if (ptr && !ptr->name.empty())
      return Fact{ptr->name, u->opSpelling == "=="};
  }
  return std::nullopt;
}

/// Deref checks inside an expression subtree (used for initializers
/// and assignment RHS, which the walk visits without descending).
void walk(const ir::Node& n, Ctx& ctx);

void checkDerefTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.ptrs.erase(r->name); // the lambda may reassign it
  }
  if (n.kind == ir::Node::Kind::Conditional) {
    walk(n, ctx); // arms see the facts of the condition
    return;
  }
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty())
    checkDerefStar(n, ctx);
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty())
    checkDerefMember(n, ctx);
  for (ir::Node* k : n.kids) {
    if (k)
      checkDerefTree(*k, ctx);
  }
}

/// Statement walk with pointer states + branch facts.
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
    checkDerefTree(*init, ctx);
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
      if (lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        // LHS deref through null: `*p = v` (lu is Unary *).
        checkDerefTree(n, ctx);
        ctx.ptrs[lu->name] = ptrStateOf(*n.kids[1], ctx);
        ctx.events.push_back(makeEvent(ctx, "assign", lu->name, n.kids[1]->loc));
      } else if (lu->kind == ir::Node::Kind::Unary && lu->opSpelling == "*" && !lu->kids.empty()) {
        // `*p = v`: deref check on the LHS, then the RHS tree.
        checkDerefTree(n, ctx);
      }
      return;
    }
  }
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty()) {
    checkDerefStar(n, ctx);
  }
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty()) {
    checkDerefMember(n, ctx);
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", n.kids.front()->loc));
  }
  if ((n.kind == ir::Node::Kind::If || n.kind == ir::Node::Kind::Conditional) &&
      n.kids.size() >= 2) {
    // Condition derefs first (if (*p) ...).
    checkDerefTree(*n.kids[0], ctx);
    std::optional<Fact> fact = extractFact(*n.kids[0]);
    auto env0 = ctx.ptrs;

    // Then branch (walked exactly once — defects and env together).
    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PtrState::Null : PtrState::NonNull;
    walk(*n.kids[1], ctx);
    auto envThen = ctx.ptrs;

    // Else branch (fall-through when absent).
    ctx.ptrs = env0;
    if (fact)
      ctx.ptrs[fact->sym] = fact->thenIsNull ? PtrState::NonNull : PtrState::Null;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.ptrs;

    // Merge: per symbol, equal branch states keep, else Unknown.
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      PtrState stT = envThen.count(s) ? envThen[s] : PtrState::Unknown;
      PtrState stE = envElse.count(s) ? envElse[s] : PtrState::Unknown;
      ctx.ptrs[s] = (stT == stE) ? stT : PtrState::Unknown;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

NullForwardChecker::NullForwardChecker() {
  meta_.id = "KGM-NUL-001";
  meta_.name = "FORWARD_NULL";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

std::vector<Defect> NullForwardChecker::analyzeFunction(const ir::Node& fn,
                                                        AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = PtrState::Unknown;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers