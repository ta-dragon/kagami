// src/kagami/checkers/uninit_ptr.cpp — KGM-UNINIT-002 implementation.

#include "checkers/uninit_ptr.h"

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

bool isArray(const ir::Node& var) {
  if (!var.type)
    return false;
  const ir::Type::Kind k = var.type->canonicalKind;
  return k == ir::Type::Kind::ConstantArray || k == ir::Type::Kind::IncompleteArray ||
         k == ir::Type::Kind::Array;
}

struct Ctx {
  std::map<std::string, bool> inited; ///< local → initialized
  std::set<std::string> reported;     ///< first-use-per-symbol dedup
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

void reportUninitPtr(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "uninit", sym, loc));
  Defect d;
  d.checker.id = "KGM-UNINIT-002";
  d.checker.name = "UNINIT_PTR";
  d.taxonomy.cwe = {457};
  d.integrity = 3; // declaration-order proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("pointer use of uninitialized local '" + sym + "'");
  ctx.defects.push_back(std::move(d));
}

/// Pointer-use check for one variable name (tracked + uninitialized +
/// not yet reported → defect).
void checkUseName(const std::string& name, const ir::SourceLocation& loc, Ctx& ctx) {
  if (name.empty())
    return;
  auto it = ctx.inited.find(name);
  if (it == ctx.inited.end())
    return; // untracked: global / callee / unknown
  if (!it->second && !ctx.reported.count(name)) {
    ctx.reported.insert(name);
    reportUninitPtr(name, loc, ctx);
  }
}

/// Pointer-use sites inside an expression subtree: deref bases and
/// member bases.
void checkUseTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.inited[r->name] = true; // the lambda may initialize it
  }
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty()) {
    const ir::Node* base = unwrapNode(n.kids.front());
    if (base && base->kind == ir::Node::Kind::DeclRef)
      checkUseName(base->name, n.loc, ctx);
  }
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty()) {
    const ir::Node* base = unwrapNode(n.kids.front());
    if (base && base->kind == ir::Node::Kind::DeclRef)
      checkUseName(base->name, n.loc, ctx);
  }
  for (ir::Node* k : n.kids) {
    if (k)
      checkUseTree(*k, ctx);
  }
}

std::string calleeOf(const ir::Node& call) {
  for (ir::Node* k : call.kids) {
    const ir::Node* c = unwrapNode(k);
    if (c && c->kind == ir::Node::Kind::DeclRef)
      return c->name;
  }
  return "";
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    checkUseTree(n, ctx);
    return;
  }
  // Variable declaration.
  if (n.kind == ir::Node::Kind::Var && !n.name.empty()) {
    const ir::Node* init = n.kids.empty() ? nullptr : n.kids.front();
    // Arrays are storage, not a scalar value: element-wise initialization is
    // not tracked, so they are never reported.
    if (isArray(n)) {
      if (init)
        checkUseTree(*init, ctx);
      return;
    }
    if (init)
      checkUseTree(*init, ctx); // pointer uses inside the initializer
    ctx.inited[n.name] = (init != nullptr);
    ctx.events.push_back(makeEvent(ctx, "decl", n.name, n.loc));
    return;
  }
  // Assignment.
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
    const ir::Node* lu = unwrapNode(n.kids[0]);
    static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    bool isAssign = false;
    for (const char* o : kOps) {
      if (n.opSpelling == o) {
        isAssign = true;
        break;
      }
    }
    if (isAssign) {
      if (lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
        if (n.opSpelling != "=")
          checkUseName(lu->name, lu->loc, ctx); // compound assign reads
        checkUseTree(*n.kids[1], ctx);          // uses inside the RHS
        ctx.inited[lu->name] = true;
        ctx.events.push_back(makeEvent(ctx, "assign", lu->name, n.kids[1]->loc));
        return;
      }
      // `*p = v` shape: a write THROUGH a pointer — the base is a use.
      checkUseTree(n, ctx);
      return;
    }
    // Plain expression statement: pointer uses inside.
    checkUseTree(n, ctx);
    return;
  }
  // Inc/dec: read + write.
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    const ir::Node* operand = unwrapNode(n.kids.front());
    if (operand && operand->kind == ir::Node::Kind::DeclRef && !operand->name.empty()) {
      checkUseName(operand->name, n.loc, ctx);
      ctx.inited[operand->name] = true;
    }
    checkUseTree(n, ctx);
    return;
  }
  // Call: free(p) uses the pointer; other args are scanned for
  // deref/member uses (plain scalar args belong to T-29).
  if (n.kind == ir::Node::Kind::Call) {
    std::string callee = calleeOf(n);
    bool seenCallee = false;
    for (ir::Node* k : n.kids) {
      if (!k)
        continue;
      const ir::Node* u = unwrapNode(k);
      if (!seenCallee && u->kind == ir::Node::Kind::DeclRef) {
        seenCallee = true;
        continue;
      }
      if (callee == "free" && u->kind == ir::Node::Kind::DeclRef)
        checkUseName(u->name, n.loc, ctx);
      checkUseTree(*k, ctx);
    }
    return;
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", n.kids.front()->loc));
    checkUseTree(*n.kids.front(), ctx);
    return;
  }
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    checkUseTree(*n.kids[0], ctx); // pointer uses in the condition
    auto env0 = ctx.inited;

    walk(*n.kids[1], ctx);
    auto envThen = ctx.inited;

    ctx.inited = env0;
    if (n.kids.size() >= 3)
      walk(*n.kids[2], ctx);
    auto envElse = ctx.inited;

    // Merge: AND (initialized in both branches → initialized).
    std::set<std::string> syms;
    for (auto& [k, v] : env0)
      syms.insert(k);
    for (auto& [k, v] : envThen)
      syms.insert(k);
    for (auto& [k, v] : envElse)
      syms.insert(k);
    for (const std::string& s : syms) {
      bool stT = envThen.count(s) ? envThen[s] : (env0.count(s) && env0[s]);
      bool stE = envElse.count(s) ? envElse[s] : (env0.count(s) && env0[s]);
      ctx.inited[s] = stT && stE;
    }
    return;
  }
  // Statement-level pointer-use sites (safety net for any walk
  // position reaching here).
  if (n.kind == ir::Node::Kind::Unary && n.opSpelling == "*" && !n.kids.empty()) {
    const ir::Node* base = unwrapNode(n.kids.front());
    if (base && base->kind == ir::Node::Kind::DeclRef)
      checkUseName(base->name, n.loc, ctx);
  }
  if (n.kind == ir::Node::Kind::MemberRef && !n.kids.empty()) {
    const ir::Node* base = unwrapNode(n.kids.front());
    if (base && base->kind == ir::Node::Kind::DeclRef)
      checkUseName(base->name, n.loc, ctx);
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

UninitPtrChecker::UninitPtrChecker() {
  meta_.id = "KGM-UNINIT-002";
  meta_.name = "UNINIT_PTR";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "uninit";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> UninitPtrChecker::analyzeFunction(const ir::Node& fn,
                                                      AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  // Parameters count as initialized.
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
      ctx.inited[k->name] = true;
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers