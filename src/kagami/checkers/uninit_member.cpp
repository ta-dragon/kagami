// src/kagami/checkers/uninit_member.cpp — KGM-UNINIT-003
// implementation.

#include "checkers/uninit_member.h"

#include <map>
#include <set>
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

struct Ctx {
  std::map<std::string, std::set<std::string>> members; ///< var → inited members
  std::set<std::string> fullyInited;                    ///< fully-initialized vars
  std::set<std::string> reported;                       ///< "var.member" dedup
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

bool isRecordType(const ir::Node& n) { return n.type && n.type->kind == ir::Type::Kind::Record; }

void reportMember(const std::string& key, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "uninit", key, loc));
  Defect d;
  d.checker.id = "KGM-UNINIT-003";
  d.checker.name = "UNINIT_MEMBER";
  d.taxonomy.cwe = {457};
  d.integrity = 3; // declaration-order proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("read of uninitialized member '" + key + "'");
  ctx.defects.push_back(std::move(d));
}

/// MemberRef READ check: base tracked, not fully initialized, member
/// absent → defect.
void checkMemberRead(const ir::Node& mem, Ctx& ctx) {
  if (mem.kids.empty() || mem.name.empty())
    return;
  const ir::Node* base = unwrapNode(mem.kids.front());
  if (!base || base->kind != ir::Node::Kind::DeclRef || base->name.empty())
    return;
  std::string key = base->name + "." + mem.name;
  if (ctx.reported.count(key))
    return;
  bool tracked = ctx.members.count(base->name) != 0 || ctx.fullyInited.count(base->name) != 0;
  if (!tracked)
    return;
  if (ctx.fullyInited.count(base->name))
    return;
  auto it = ctx.members.find(base->name);
  if (it != ctx.members.end() && it->second.count(mem.name))
    return; // member initialized
  ctx.reported.insert(key);
  reportMember(key, mem.loc, ctx);
}

/// Copy semantics: q = p (or `struct P q = p;`).
void copyMemberState(const std::string& src, const std::string& dst, Ctx& ctx) {
  if (ctx.fullyInited.count(src)) {
    ctx.fullyInited.insert(dst);
    ctx.members.erase(dst);
  } else {
    auto it = ctx.members.find(src);
    if (it != ctx.members.end())
      ctx.members[dst] = it->second;
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.fullyInited.insert(r->name); // the lambda may initialize it
  }
  // Variable declaration (Record-typed).
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && isRecordType(n)) {
    ctx.events.push_back(makeEvent(ctx, "decl", n.name, n.loc));
    if (n.kids.empty()) {
      ctx.members[n.name] = {}; // tracked, all members uninitialized
      return;
    }
    const ir::Node* init = unwrapNode(n.kids.front());
    if (init && (init->kind == ir::Node::Kind::InitList ||
                 init->kind == ir::Node::Kind::ImplicitValueInit)) {
      ctx.fullyInited.insert(n.name); // v0: any initializer → full
      return;
    }
    if (init && init->kind == ir::Node::Kind::DeclRef && !init->name.empty()) {
      copyMemberState(init->name, n.name, ctx);
      return;
    }
    ctx.members[n.name] = {}; // other initializer: conservative
    return;
  }
  // Parameter: assumed initialized.
  if (n.kind == ir::Node::Kind::ParmVar && !n.name.empty() && isRecordType(n)) {
    ctx.fullyInited.insert(n.name);
    return;
  }
  // Assignment.
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    if (lu && lu->kind == ir::Node::Kind::Binary) {
      // (unreachable guard; kept for clarity)
    }
    if (n.opSpelling == "=" && lu) {
      if (lu->kind == ir::Node::Kind::MemberRef && !lu->name.empty() && !lu->kids.empty()) {
        // Member write: p.a = v.
        const ir::Node* base = unwrapNode(lu->kids.front());
        if (base && base->kind == ir::Node::Kind::DeclRef && !base->name.empty()) {
          ctx.members[base->name].insert(lu->name);
          ctx.events.push_back(makeEvent(ctx, "assign", base->name + "." + lu->name, lu->loc));
        }
        // RHS member reads.
        for (ir::Node* k : n.kids) {
          if (k && k != lu)
            walk(*k, ctx);
        }
        return;
      }
      if (lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        const ir::Node* rhs = unwrapNode(n.kids[1]);
        if (rhs && rhs->kind == ir::Node::Kind::DeclRef && !rhs->name.empty()) {
          copyMemberState(rhs->name, lu->name, ctx);
          ctx.events.push_back(makeEvent(ctx, "assign", lu->name, rhs->loc));
          return;
        }
      }
    }
  }
  // MemberRef read site.
  if (n.kind == ir::Node::Kind::MemberRef)
    checkMemberRead(n, ctx);
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

UninitMemberChecker::UninitMemberChecker() {
  meta_.id = "KGM-UNINIT-003";
  meta_.name = "UNINIT_MEMBER";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "uninit";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> UninitMemberChecker::analyzeFunction(const ir::Node& fn,
                                                         AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers