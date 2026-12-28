// src/kagami/checkers/uninit_scalar.cpp — KGM-UNINIT-001 implementation.

#include "checkers/uninit_scalar.h"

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
  std::set<std::string> reported;     ///< first-read-per-symbol dedup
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

void reportUninit(const std::string& sym, const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "uninit", sym, "", loc));
  Defect d;
  d.checker.id = "KGM-UNINIT-001";
  d.checker.name = "UNINIT_SCALAR";
  d.taxonomy.cwe = {457};
  d.integrity = 3; // declaration-order proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back("read of uninitialized local '" + sym + "'");
  ctx.defects.push_back(std::move(d));
}

/// Read check for one DeclRef node (tracked local + not initialized
/// + not yet reported → defect).
void checkReadName(const ir::Node& ref, Ctx& ctx) {
  if (ref.name.empty())
    return;
  auto it = ctx.inited.find(ref.name);
  if (it == ctx.inited.end())
    return; // untracked: global / callee / unknown
  if (!it->second && !ctx.reported.count(ref.name)) {
    ctx.reported.insert(ref.name);
    reportUninit(ref.name, ref.loc, ctx);
  }
}

/// Read checks inside an expression subtree.
void checkReadTree(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    for (const ir::Node* r : n.refCaptures)
      ctx.inited[r->name] = true; // the lambda may initialize it
  }
  const ir::Node* u = unwrapNode(&n);
  if (u->kind == ir::Node::Kind::DeclRef)
    checkReadName(*u, ctx);
  for (ir::Node* k : u->kids) {
    if (k)
      checkReadTree(*k, ctx);
  }
}

void walk(const ir::Node& n, Ctx& ctx) {
  if (n.kind == ir::Node::Kind::Lambda) {
    checkReadTree(n, ctx);
    return;
  }
  // Variable declaration.
  if (n.kind == ir::Node::Kind::Var && !n.name.empty()) {
    const ir::Node* init = n.kids.empty() ? nullptr : n.kids.front();
    // Arrays are storage, not a scalar value: element-wise initialization is
    // not tracked, so they are never reported.
    if (isArray(n)) {
      if (init)
        checkReadTree(*init, ctx);
      return;
    }
    if (init)
      checkReadTree(*init, ctx); // reads inside the initializer
    ctx.inited[n.name] = (init != nullptr);
    ctx.events.push_back(makeEvent(ctx, "decl", n.name, "", n.loc));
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
    if (isAssign && lu && lu->kind == ir::Node::Kind::DeclRef && !lu->name.empty()) {
      if (n.opSpelling != "=")
        checkReadName(*lu, ctx); // compound assign reads the target
      checkReadTree(*n.kids[1], ctx);
      ctx.inited[lu->name] = true;
      ctx.events.push_back(makeEvent(ctx, "assign", lu->name, "", n.kids[1]->loc));
      return;
    }
    // Other assignment shapes (*p = v): reads inside the whole tree.
    checkReadTree(n, ctx);
    return;
  }
  // Inc/dec: read + write.
  if (n.kind == ir::Node::Kind::Unary && !n.kids.empty() &&
      (n.opSpelling == "++" || n.opSpelling == "--")) {
    const ir::Node* operand = unwrapNode(n.kids.front());
    if (operand && operand->kind == ir::Node::Kind::DeclRef && !operand->name.empty()) {
      checkReadName(*operand, ctx);
      ctx.inited[operand->name] = true;
    }
    checkReadTree(n, ctx);
    return;
  }
  // Call: callee reference skipped, arguments checked.
  if (n.kind == ir::Node::Kind::Call) {
    bool seenCallee = false;
    for (ir::Node* k : n.kids) {
      if (!k)
        continue;
      const ir::Node* u = unwrapNode(k);
      if (!seenCallee && u->kind == ir::Node::Kind::DeclRef) {
        seenCallee = true;
        continue;
      }
      checkReadTree(*k, ctx);
    }
    return;
  }
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty()) {
    ctx.events.push_back(makeEvent(ctx, "assign", "return", "", n.kids.front()->loc));
    checkReadTree(*n.kids.front(), ctx);
    return;
  }
  if (n.kind == ir::Node::Kind::If && n.kids.size() >= 2) {
    checkReadTree(*n.kids[0], ctx); // condition reads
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
  // Generic DeclRef read site.
  if (n.kind == ir::Node::Kind::DeclRef) {
    checkReadName(n, ctx);
    return;
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

UninitScalarChecker::UninitScalarChecker() {
  meta_.id = "KGM-UNINIT-001";
  meta_.name = "UNINIT_SCALAR";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "uninit";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> UninitScalarChecker::analyzeFunction(const ir::Node& fn,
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