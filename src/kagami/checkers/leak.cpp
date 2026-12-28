// src/kagami/checkers/leak.cpp — KGM-MEM-001 implementation.

#include "checkers/leak.h"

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

/// A tracked heap object.
struct HeapInfo {
  ir::SourceLocation allocLoc; ///< allocation site (defect location)
  bool freed = false;
};

struct Ctx {
  std::map<std::string, std::string> ptrs; ///< variable → heap token ("" = none)
  std::map<std::string, HeapInfo> heap;    ///< token → object (insertion-ordered)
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

/// Fresh heap token.
std::string freshToken(Ctx& ctx) { return "heap" + std::to_string(++ctx.counter); }

/// Allocate: record the object, return the token.
std::string allocObject(const ir::Node& call, Ctx& ctx) {
  std::string token = freshToken(ctx);
  ctx.heap[token] = HeapInfo{call.loc, false};
  return token;
}

/// Callee name of a Call node (first DeclRef child), or "".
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

/// Token referenced by a variable ("" when none).
std::string tokenOfVar(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? std::string() : it->second;
}

/// Token produced by an RHS expression ("" when none/unknown).
std::string tokenOfRhs(const ir::Node& rhs, Ctx& ctx, const std::string& target) {
  const ir::Node* u = unwrapNode(&rhs);
  if (u && u->kind == ir::Node::Kind::New && !u->isPlacement)
    return allocObject(*u, ctx);
  if (u && u->kind == ir::Node::Kind::Call) {
    std::string callee = calleeOf(*u);
    if (callee == "malloc" || callee == "calloc") {
      return allocObject(*u, ctx);
    }
    if (callee == "realloc") {
      // realloc consumes the target's old block (v0 ownership rule).
      std::string old = tokenOfVar(ctx, target);
      if (!old.empty()) {
        auto h = ctx.heap.find(old);
        if (h != ctx.heap.end())
          h->second.freed = true;
      }
      return allocObject(*u, ctx);
    }
    return std::string(); // unknown callee → reference dropped
  }
  if (u && u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return tokenOfVar(ctx, u->name); // alias
  return std::string();
}

void reportLeak(const std::string& token, const HeapInfo& info, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "leak", token, "", info.allocLoc));
  Defect d;
  d.checker.id = "KGM-MEM-001";
  d.checker.name = "LEAK";
  d.taxonomy.cwe = {401};
  d.taxonomy.standards = {{"CERT", {"MEM03-C"}}};
  d.integrity = 2; // statement-order walk; path-precise later
  d.impact = Impact::Medium;
  d.location.file = info.allocLoc.file;
  d.location.line = static_cast<int>(info.allocLoc.line);
  d.location.column = static_cast<int>(info.allocLoc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("heap object " + token + " never freed");
  ctx.defects.push_back(std::move(d));
}

/// A lambda that captures a pointer may release or keep it: ownership escapes.
void escapeCaptures(const ir::Node& lambda, Ctx& ctx) {
  for (const std::vector<ir::Node*>* list : {&lambda.kids, &lambda.refCaptures}) {
    for (const ir::Node* k : *list) {
      const ir::Node* u = unwrapNode(k);
      if (!u || u->kind != ir::Node::Kind::DeclRef)
        continue;
      auto h = ctx.heap.find(tokenOfVar(ctx, u->name));
      if (h != ctx.heap.end())
        h->second.freed = true;
    }
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda)
    escapeCaptures(n, ctx);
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
    const ir::Node* ru = unwrapNode(rhs);
    if (ru && ru->kind == ir::Node::Kind::Lambda)
      escapeCaptures(*ru, ctx);
    // free(p) is a Call statement — handled below; here the RHS may
    // itself be a call whose result is stored.
    if (ru && ru->kind == ir::Node::Kind::Call) {
      std::string callee = calleeOf(*ru);
      if (callee == "free") {
        // free(p) as an rhs is odd; fall through to the call handling.
      } else {
        std::string token = tokenOfRhs(*rhs, ctx, target);
        ctx.ptrs[target] = token;
        if (!token.empty()) {
          ctx.events.push_back(makeEvent(ctx, "alloc", target, token, ru->loc));
        } else {
          ctx.events.push_back(makeEvent(ctx, "assign", target, "", ru->loc));
        }
        return;
      }
    }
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
        if (h != ctx.heap.end())
          h->second.freed = true;
        ctx.events.push_back(makeEvent(ctx, "free", arg->name, token, n.loc));
      }
    }
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty())
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));

  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

LeakChecker::LeakChecker() {
  meta_.id = "KGM-MEM-001";
  meta_.name = "LEAK";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "mem";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> LeakChecker::analyzeFunction(const ir::Node& fn, AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = std::string();
  }
  walk(fn, ctx);

  // Every never-freed token leaks (defect at the allocation site).
  for (auto& [token, info] : ctx.heap) {
    if (!info.freed)
      reportLeak(token, info, ctx);
  }
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers