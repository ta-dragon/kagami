// src/kagami/checkers/shift_problem.cpp — KGM-INT-005 implementation.

#include "checkers/shift_problem.h"

#include <map>
#include <string>
#include <vector>

#include "midend/range.h"

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;
using namespace kagami::midend;

const ir::Node* unwrapNode(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

struct Ctx {
  std::map<std::string, IntRange> ranges; ///< symbol → range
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

/// Range of an integer expression (nullopt: untracked; T-31 scheme).
std::optional<IntRange> exprRange(const ir::Node& n, const Ctx& ctx) {
  const ir::Node* u = unwrapNode(&n);
  if (u->kind == ir::Node::Kind::IntegerLiteral && u->intValue)
    return rangeOf(*u->intValue);
  if (u->kind == ir::Node::Kind::DeclRef && !u->name.empty()) {
    auto it = ctx.ranges.find(u->name);
    return it == ctx.ranges.end() ? std::nullopt : std::optional<IntRange>(it->second);
  }
  if (u->kind == ir::Node::Kind::Binary && u->kids.size() == 2) {
    auto a = exprRange(*u->kids[0], ctx);
    auto b = exprRange(*u->kids[1], ctx);
    if (a && b)
      return rangeBinaryOp(u->opSpelling, *a, *b).range;
    return std::nullopt;
  }
  if (u->kind == ir::Node::Kind::Unary && !u->kids.empty() &&
      (u->opSpelling == "-" || u->opSpelling == "+" || u->opSpelling == "~")) {
    auto a = exprRange(*u->kids.front(), ctx);
    if (a)
      return rangeUnary(u->opSpelling, *a).range;
  }
  return std::nullopt;
}

/// Bit width of a shift result (result type, then left operand,
/// then 32).
unsigned shiftWidth(const ir::Node& shift, const Ctx& ctx) {
  if (shift.type && shift.type->sizeBytes)
    return shift.type->sizeBytes * 8;
  if (shift.kids.size() >= 1) {
    const ir::Node* lhs = unwrapNode(shift.kids[0]);
    if (lhs && lhs->type && lhs->type->sizeBytes)
      return lhs->type->sizeBytes * 8;
  }
  return 32;
}

void reportShift(const std::string& dir, const IntRange& amount, unsigned width,
                 const ir::SourceLocation& loc, Ctx& ctx) {
  ctx.events.push_back(makeEvent(ctx, "shift", "", dir, loc));
  Defect d;
  d.checker.id = "KGM-INT-005";
  d.checker.name = "SHIFT_PROBLEM";
  d.taxonomy.cwe = {758};
  d.integrity = 3; // range proof
  d.impact = Impact::Medium;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = ctx.fn->name;
  d.notes.push_back(dir == "negative" ? "shift amount range " + amount.toString() +
                                            " goes negative (width " + std::to_string(width) + ")"
                                      : "shift amount range " + amount.toString() +
                                            " reaches or exceeds width " + std::to_string(width));
  ctx.defects.push_back(std::move(d));
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Range propagation.
  if (n.kind == ir::Node::Kind::Var && !n.name.empty() && !n.kids.empty()) {
    auto r = exprRange(*n.kids.front(), ctx);
    if (r)
      ctx.ranges[n.name] = *r;
  }
  if (n.kind == ir::Node::Kind::Binary && n.kids.size() >= 2) {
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
      auto r = exprRange(*n.kids[1], ctx);
      if (r)
        ctx.ranges[lu->name] = *r;
    }
    // Shift sites: << >> <<= >>=.
    if ((n.opSpelling == "<<" || n.opSpelling == ">>" || n.opSpelling == "<<=" ||
         n.opSpelling == ">>=")) {
      auto amount = exprRange(*n.kids[1], ctx);
      if (amount && !amount->isEmpty()) {
        unsigned width = shiftWidth(n, ctx);
        if (amount->lo < 0)
          reportShift("negative", *amount, width, n.loc, ctx);
        else if (static_cast<long long>(width) <= amount->hi)
          reportShift("big", *amount, width, n.loc, ctx);
      }
    }
  }
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

ShiftProblemChecker::ShiftProblemChecker() {
  meta_.id = "KGM-INT-005";
  meta_.name = "SHIFT_PROBLEM";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> ShiftProblemChecker::analyzeFunction(const ir::Node& fn,
                                                         AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers