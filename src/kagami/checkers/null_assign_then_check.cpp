// src/kagami/checkers/null_assign_then_check.cpp — KGM-NUL-006
// implementation.

#include "checkers/null_assign_then_check.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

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
  std::map<std::string, PState> ptrs;    ///< symbol → current state
  std::map<std::string, PState> pending; ///< symbol → pending assign state
  std::set<std::string> reported;        ///< first-report-per-symbol dedup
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

/// NULL-comparison condition shape.
struct Shape {
  std::string sym;
  enum Kind { Bare, Eq0, Neq0, Bang } kind = Bare;
};

std::optional<Shape> nullShape(const ir::Node& cond) {
  const ir::Node* u = unwrapNode(&cond);
  if (!u)
    return std::nullopt;
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return Shape{u->name, Shape::Bare};
  if (u->kind == ir::Node::Kind::Unary && u->opSpelling == "!" && !u->kids.empty()) {
    const ir::Node* inner = unwrapNode(u->kids.front());
    if (inner && inner->kind == ir::Node::Kind::DeclRef && !inner->name.empty())
      return Shape{inner->name, Shape::Bang};
  }
  if (u->kind == ir::Node::Kind::Binary && (u->opSpelling == "==" || u->opSpelling == "!=") &&
      u->kids.size() == 2) {
    const ir::Node* a = unwrapNode(u->kids[0]);
    const ir::Node* b = unwrapNode(u->kids[1]);
    auto zeroLit = [](const ir::Node* n) {
      return n->kind == ir::Node::Kind::IntegerLiteral && n->intValue && *n->intValue == 0;
    };
    if (a && a->kind == ir::Node::Kind::DeclRef && !a->name.empty() && zeroLit(b))
      return Shape{a->name, u->opSpelling == "==" ? Shape::Eq0 : Shape::Neq0};
    if (b && b->kind == ir::Node::Kind::DeclRef && !b->name.empty() && zeroLit(a))
      return Shape{b->name, u->opSpelling == "==" ? Shape::Eq0 : Shape::Neq0};
  }
  return std::nullopt;
}

void reportCheck(const Shape& sh, PState st, const ir::SourceLocation& loc, Ctx& ctx) {
  // Does the check hold given the pending state?
  bool holds;
  switch (sh.kind) {
  case Shape::Bare:
  case Shape::Neq0:
    holds = (st == PState::NonNull);
    break;
  case Shape::Eq0:
  case Shape::Bang:
    holds = (st == PState::Null);
    break;
  default:
    holds = false;
    break;
  }
  const char* dir = holds ? "always true" : "always false";
  ctx.events.push_back(makeEvent(ctx, "deadcheck", sh.sym, dir, loc));
  Defect d;
  d.checker.id = "KGM-NUL-006";
  d.checker.name = "NULL_ASSIGN_THEN_CHECK";
  d.taxonomy.cwe = {holds ? 570 : 571};
  d.integrity = 3; // assignment adjacency proof
  d.impact = Impact::Low;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("NULL check of '" + sh.sym + "' immediately after assignment" + " (state: " +
                    (st == PState::Null ? "null" : "non-null") + "; check " + dir + ")");
  ctx.defects.push_back(std::move(d));
}

/// Does a subtree mention the symbol anywhere?
bool mentionsSym(const ir::Node& n, const std::string& sym) {
  if (n.kind == ir::Node::Kind::DeclRef && n.name == sym)
    return true;
  for (ir::Node* k : n.kids) {
    if (k && mentionsSym(*k, sym))
      return true;
  }
  return false;
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Compound / function body: statement-level iteration with the
  // pending-slot protocol.
  if (n.kind == ir::Node::Kind::Compound || n.kind == ir::Node::Kind::Function) {
    for (ir::Node* k : n.kids) {
      if (!k)
        continue;
      if (k->kind == ir::Node::Kind::ParmVar) {
        ctx.ptrs[k->name] = PState::Unknown;
        continue;
      }
      // Var init (wrapped in a DeclStmt): pending slot.
      const ir::Node* decl = k;
      if (decl->kind == ir::Node::Kind::DeclStmt && !decl->kids.empty())
        decl = decl->kids.front();
      if (decl->kind == ir::Node::Kind::Var && !decl->name.empty() && !decl->kids.empty()) {
        PState st = ptrStateOf(*decl->kids.front(), ctx);
        ctx.ptrs[decl->name] = st;
        ctx.pending[decl->name] = st;
        ctx.events.push_back(makeEvent(ctx, "decl", decl->name, "", decl->loc));
        continue;
      }
      // Assignment: pending slot.
      if (k->kind == ir::Node::Kind::Binary && k->kids.size() >= 2) {
        const ir::Node* lu = unwrapNode(k->kids[0]);
        static const char* kOps[] = {
            "=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
        bool isAssign = false;
        for (const char* o : kOps) {
          if (k->opSpelling == o) {
            isAssign = true;
            break;
          }
        }
        if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
          PState st = ptrStateOf(*k->kids[1], ctx);
          ctx.ptrs[lu->name] = st;
          ctx.pending[lu->name] = st;
          ctx.events.push_back(makeEvent(ctx, "assign", lu->name, "", k->kids[1]->loc));
          continue;
        }
      }
      // If: pending check on the condition shape, then branches.
      if (k->kind == ir::Node::Kind::If && k->kids.size() >= 2) {
        if (auto sh = nullShape(*k->kids[0])) {
          auto it = ctx.pending.find(sh->sym);
          if (it != ctx.pending.end() && it->second != PState::Unknown &&
              !ctx.reported.count(sh->sym)) {
            ctx.reported.insert(sh->sym);
            reportCheck(*sh, it->second, k->kids[0]->loc, ctx);
          }
          ctx.pending.erase(sh->sym); // consumed by the check
        }
        walk(*k->kids[1], ctx);
        if (k->kids.size() >= 3)
          walk(*k->kids[2], ctx);
        continue;
      }
      // Other statement: mention-clear pending slots, then recurse.
      for (auto pit = ctx.pending.begin(); pit != ctx.pending.end();) {
        if (mentionsSym(*k, pit->first))
          pit = ctx.pending.erase(pit);
        else
          ++pit;
      }
      walk(*k, ctx);
    }
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

NullAssignThenCheckChecker::NullAssignThenCheckChecker() {
  meta_.id = "KGM-NUL-006";
  meta_.name = "NULL_ASSIGN_THEN_CHECK";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "null";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<Defect> NullAssignThenCheckChecker::analyzeFunction(const ir::Node& fn,
                                                                AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers