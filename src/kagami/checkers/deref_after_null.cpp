// src/kagami/checkers/deref_after_null.cpp — KGM-NUL-003 implementation.

#include "checkers/deref_after_null.h"

#include <map>
#include <optional>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

enum class PState { Unknown, Null, Valid };

/// Pointer info: current state + "ever valid" history.
struct PtrInfo {
  PState state = PState::Unknown;
  bool wasValid = false;
};

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, PtrInfo> ptrs;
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

PtrInfo infoOf(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? PtrInfo{} : it->second;
}

/// PtrInfo produced by an RHS expression.
PtrInfo ptrInfoOf(const ir::Node& rhs, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (ir::isNullConstant(u))
    return PtrInfo{PState::Null, false};
  if (u->kind == ir::Node::Kind::New)
    return PtrInfo{PState::Valid, true};
  if (u->kind == ir::Node::Kind::IntegerLiteral) {
    return PtrInfo{PState::Unknown, false};
  }
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "&")
    return PtrInfo{PState::Valid, true};
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return infoOf(ctx, u->name); // copy state + history
  if (u->kind == ir::Node::Kind::Call) {
    for (ir::Node* k : u->kids) {
      const ir::Node* c = unwrapNode(k);
      if (c && c->kind == ir::Node::Kind::DeclRef) {
        if (c->name == "malloc" || c->name == "calloc" || c->name == "realloc")
          return PtrInfo{PState::Valid, true};
        break;
      }
    }
  }
  return PtrInfo{PState::Unknown, false};
}

void reportDeref(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "deref", sym, loc));
  Defect d;
  d.checker.id = "KGM-NUL-003";
  d.checker.name = "DEREF_AFTER_NULL";
  d.taxonomy.cwe = {476};
  d.taxonomy.standards = {{"CERT", {"MEM03-C"}}};
  d.integrity = 3; // valid → null → deref, straight-line proven
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("pointer '" + sym + "' was valid, assigned null, dereferenced without check");
  ctx.defects.push_back(std::move(d));
}

/// Deref check: Null state + wasValid history → defect.
void checkDerefName(const std::string& name, const ir::SourceLocation& loc, Ctx& ctx) {
  if (name.empty())
    return;
  PtrInfo info = infoOf(ctx, name);
  if (info.state == PState::Null && info.wasValid)
    reportDeref(name, loc, ctx);
}

void checkDerefStar(const ir::Node& star, Ctx& ctx) {
  if (star.kids.empty())
    return;
  const ir::Node* base = unwrapNode(star.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef)
    checkDerefName(base->name, star.loc, ctx);
}

void checkDerefMember(const ir::Node& mem, Ctx& ctx) {
  if (mem.kids.empty())
    return;
  const ir::Node* base = unwrapNode(mem.kids.front());
  if (base && base->kind == ir::Node::Kind::DeclRef)
    checkDerefName(base->name, mem.loc, ctx);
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
    ctx.ptrs[n.name] = ptrInfoOf(*init, ctx);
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
      checkDerefTree(n, ctx); // covers `*p = v` LHS + RHS derefs
      if (lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        PtrInfo info = ptrInfoOf(*n.kids[1], ctx);
        if (info.state == PState::Null) {
          // Null assignment: the history flag survives (that is the
          // whole point of DEREF_AFTER_NULL).
          info.wasValid = infoOf(ctx, lu->name).wasValid;
        }
        ctx.ptrs[lu->name] = info;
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
  if ((n.kind == ir::Node::Kind::If || n.kind == ir::Node::Kind::Conditional) &&
      n.kids.size() >= 2) {
    checkDerefTree(*n.kids[0], ctx);
    std::optional<Fact> fact = extractFact(*n.kids[0]);
    auto env0 = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact) {
      PtrInfo& info = ctx.ptrs[fact->sym];
      info.state = fact->thenIsNull ? PState::Null : PState::Valid;
    }
    walk(*n.kids[1], ctx);
    auto envThen = ctx.ptrs;

    ctx.ptrs = env0;
    if (fact) {
      PtrInfo& info = ctx.ptrs[fact->sym];
      info.state = fact->thenIsNull ? PState::Valid : PState::Null;
    }
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.ptrs;

    // Merge: equal states keep / differ → Unknown; wasValid = union.
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      PtrInfo stT = envThen.count(s) ? envThen[s] : PtrInfo{};
      PtrInfo stE = envElse.count(s) ? envElse[s] : PtrInfo{};
      PtrInfo merged;
      merged.state = (stT.state == stE.state) ? stT.state : PState::Unknown;
      merged.wasValid = stT.wasValid || stE.wasValid;
      ctx.ptrs[s] = merged;
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

DerefAfterNullChecker::DerefAfterNullChecker() {
  meta_.id = "KGM-NUL-003";
  meta_.name = "DEREF_AFTER_NULL";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DerefAfterNullChecker::analyzeFunction(const ir::Node& fn,
                                                           AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = PtrInfo{};
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers