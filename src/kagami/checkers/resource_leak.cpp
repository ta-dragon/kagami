// src/kagami/checkers/resource_leak.cpp — KGM-MEM-002 implementation.

#include "checkers/resource_leak.h"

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

/// A tracked resource handle.
struct ResInfo {
  ir::SourceLocation acquireLoc; ///< acquire site (defect location)
  bool released = false;
};

struct Ctx {
  std::map<std::string, std::string> ptrs; ///< variable → token ("" = none)
  std::map<std::string, ResInfo> res;      ///< token → handle (insertion-ordered)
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

std::string freshToken(Ctx& ctx) { return "res" + std::to_string(++ctx.counter); }

/// Callee name of a Call node (first DeclRef child), or "".
std::string calleeOf(const ir::Node& call) {
  for (ir::Node* k : call.kids) {
    const ir::Node* c = unwrapNode(k);
    if (c && c->kind == ir::Node::Kind::DeclRef)
      return c->name;
  }
  return "";
}

std::string tokenOfVar(const Ctx& ctx, const std::string& name) {
  auto it = ctx.ptrs.find(name);
  return it == ctx.ptrs.end() ? std::string() : it->second;
}

/// Token produced by an RHS expression ("" when none/unknown).
std::string tokenOfRhs(const ir::Node& rhs, Ctx& ctx) {
  const ir::Node* u = unwrapNode(&rhs);
  if (u && u->kind == ir::Node::Kind::Call) {
    std::string callee = calleeOf(*u);
    if (callee == "fopen" || callee == "open") {
      std::string token = freshToken(ctx);
      ctx.res[token] = ResInfo{u->loc, false};
      return token;
    }
    return std::string(); // other callee → reference dropped
  }
  if (u && u->kind == ir::Node::Kind::DeclRef && !u->name.empty())
    return tokenOfVar(ctx, u->name); // alias
  return std::string();
}

void reportLeak(const std::string& token, const ResInfo& info, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "leak", token, "", info.acquireLoc));
  Defect d;
  d.checker.id = "KGM-MEM-002";
  d.checker.name = "RESOURCE_LEAK";
  d.taxonomy.cwe = {404};
  d.integrity = 2; // statement-order walk; path-precise later
  d.impact = Impact::Medium;
  d.location.file = info.acquireLoc.file;
  d.location.line = static_cast<int>(info.acquireLoc.line);
  d.location.column = static_cast<int>(info.acquireLoc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("resource " + token + " never released");
  ctx.defects.push_back(std::move(d));
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Assignment-like: Var init or Binary =.
  std::string target;
  const ir::Node* rhs = nullptr;
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    target = n.name;
    rhs = n.kids.front();
  } else if (n.kind == ir::Node::Kind::DeclStmt && !n.kids.empty()) {
    const ir::Node* inner = n.kids.front();
    if (inner && inner->kind == ir::Node::Kind::Var && !inner->name.empty() &&
        !inner->kids.empty()) {
      target = inner->name;
      rhs = inner->kids.front();
    }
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
    std::string token = tokenOfRhs(*rhs, ctx);
    ctx.ptrs[target] = token;
    ctx.events.push_back(
        makeEvent(ctx, token.empty() ? "assign" : "acquire", target, token, rhs->loc));
    return;
  }

  // fclose(p) / close(p) statement.
  if (n.kind == ir::Node::Kind::Call) {
    std::string callee = calleeOf(n);
    if ((callee == "fclose" || callee == "close") && n.kids.size() >= 2) {
      const ir::Node* arg = unwrapNode(n.kids[1]);
      if (arg && arg->kind == ir::Node::Kind::DeclRef && !arg->name.empty()) {
        std::string token = tokenOfVar(ctx, arg->name);
        if (!token.empty()) {
          auto h = ctx.res.find(token);
          if (h != ctx.res.end())
            h->second.released = true;
          ctx.events.push_back(makeEvent(ctx, "release", arg->name, token, n.loc));
        }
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

ResourceLeakChecker::ResourceLeakChecker() {
  meta_.id = "KGM-MEM-002";
  meta_.name = "RESOURCE_LEAK";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "mem";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 2;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> ResourceLeakChecker::analyzeFunction(const ir::Node& fn,
                                                         AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.ptrs[k->name] = std::string();
  }
  walk(fn, ctx);

  // Every never-released token leaks (defect at the acquire site).
  for (auto& [token, info] : ctx.res) {
    if (!info.released)
      reportLeak(token, info, ctx);
  }
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers