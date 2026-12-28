// src/kagami/checkers/double_free.cpp — KGM-MEM-004 implementation.

#include "checkers/double_free.h"

#include <map>
#include <string>
#include <vector>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct HeapInfo {
  ir::SourceLocation allocLoc;
  bool freed = false;
};

struct Ctx {
  std::map<std::string, std::string> ptrs; ///< variable → token ("" = none)
  std::map<std::string, HeapInfo> heap;
  unsigned counter = 0;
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

std::string calleeOf(const ir::Node& call) {
  for (ir::Node* k : call.kids) {
    const ir::Node* c = unwrapNode(k);
    if (c && c->kind == ir::Node::Kind::DeclRef)
      return c->name;
  }
  return "";
}

/// Operand released by `free(p)` or `delete p`; nullptr for other nodes.
const ir::Node* releasedOperand(const ir::Node& n) {
  if (n.kind == ir::Node::Kind::Delete)
    return n.kids.empty() ? nullptr : n.kids.front();
  if (n.kind == ir::Node::Kind::Call && calleeOf(n) == "free" && n.kids.size() >= 2)
    return n.kids[1];
  return nullptr;
}

std::string tokenOfVar(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? std::string() : it->second;
}

/// Fresh token + registration.
std::string allocToken(const ir::Node& call, Ctx& ctx) {
  std::string token = "heap" + std::to_string(++ctx.counter);
  ctx.heap[token] = HeapInfo{call.loc, false};
  return token;
}

/// Token produced by an RHS expression.
std::string tokenOfRhs(const ir::Node& rhs, Ctx& ctx, const std::string& target) {
  const ir::Node* u = unwrapNode(&rhs);
  if (u && u->kind == ir::Node::Kind::New && !u->isPlacement)
    return allocToken(*u, ctx);
  if (u && u->kind == ir::Node::Kind::Call) {
    std::string callee = calleeOf(*u);
    if (callee == "malloc" || callee == "calloc")
      return allocToken(*u, ctx);
    if (callee == "realloc") {
      // realloc consumes the target's old block (T-26 ownership rule).
      std::string old = tokenOfVar(ctx, target);
      if (!old.empty()) {
        auto h = ctx.heap.find(old);
        if (h != ctx.heap.end())
          h->second.freed = true;
      }
      return allocToken(*u, ctx);
    }
    return std::string();
  }
  if (u && u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return tokenOfVar(ctx, u->name); // alias
  return std::string();
}

void reportDoubleFree(const std::string& sym, const std::string& token,
                      const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "doublefree", sym, token, loc));
  Defect d;
  d.checker.id = "KGM-MEM-004";
  d.checker.name = "DOUBLE_FREE";
  d.taxonomy.cwe = {415};
  d.taxonomy.standards = {{"CERT", {"MEM03-C"}}};
  d.integrity = 2; // statement-order walk; path-precise later
  d.impact = Impact::High;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("object " + token + " freed twice via '" + sym + "'");
  ctx.defects.push_back(std::move(d));
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Try && !n.kids.empty()) {
    // A handler starts from the state before the try and does not flow on.
    auto entry_ptrs = ctx.ptrs;
    auto entry_heap = ctx.heap;
    walk(*n.kids.front(), ctx);
    auto after_ptrs = ctx.ptrs;
    auto after_heap = ctx.heap;
    for (size_t i = 1; i < n.kids.size(); ++i) {
      ctx.ptrs = entry_ptrs;
      ctx.heap = entry_heap;
      walk(*n.kids[i], ctx);
    }
    ctx.ptrs = after_ptrs;
    ctx.heap = after_heap;
    return;
  }
  // Assignment-like: Var init or Binary =.
  std::string target;
  const ir::Node* rhs = nullptr;
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    target = n.name;
    rhs = n.kids.front();
  } else if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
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
      target = lu->name;
      rhs = n.kids[1];
    }
  }
  if (rhs) {
    std::string token = tokenOfRhs(*rhs, ctx, target);
    ctx.ptrs[target] = token;
    ctx.events.push_back(
        makeEvent(ctx, token.empty() ? "assign" : "alloc", target, token, rhs->loc));
    return;
  }

  // free(p) statement.
  if (const ir::Node* released = releasedOperand(n)) {
    const ir::Node* arg = unwrapNode(released);
    if (arg && arg->kind == ir::Node::Kind::DeclRef && !arg->name.empty()) {
      std::string token = tokenOfVar(ctx, arg->name);
      if (!token.empty()) {
        auto h = ctx.heap.find(token);
        if (h != ctx.heap.end()) {
          if (h->second.freed) {
            // Second free of the same object.
            reportDoubleFree(arg->name, token, n.loc, ctx);
          } else {
            h->second.freed = true;
            ctx.events.push_back(makeEvent(ctx, "free", arg->name, token, n.loc));
          }
        }
      }
    }
    // Empty token → free(NULL)-style no-op (v0: skipped).
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty())
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));

  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

DoubleFreeChecker::DoubleFreeChecker() {
  meta_.id = "KGM-MEM-004";
  meta_.name = "DOUBLE_FREE";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "mem";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::High;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DoubleFreeChecker::analyzeFunction(const ir::Node& fn,
                                                       AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = std::string();
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers