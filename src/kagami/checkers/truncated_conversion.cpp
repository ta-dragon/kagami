// src/kagami/checkers/truncated_conversion.cpp — KGM-INT-003
// implementation.

#include "checkers/truncated_conversion.h"

#include <climits>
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

/// Target value range of a type (sizeBytes + Kind signedness;
/// fallback width table when sizeBytes is unknown).
std::optional<IntRange> targetRange(const ir::Type* t) {
  if (!t)
    return std::nullopt;
  unsigned bits = t->sizeBytes * 8;
  if (bits == 0) {
    switch (t->kind) {
    case ir::Type::Kind::Char:
    case ir::Type::Kind::SChar:
    case ir::Type::Kind::UChar:
      bits = 8;
      break;
    case ir::Type::Kind::Short:
    case ir::Type::Kind::UShort:
      bits = 16;
      break;
    case ir::Type::Kind::Int:
    case ir::Type::Kind::UInt:
    case ir::Type::Kind::Long:
    case ir::Type::Kind::ULong:
      bits = 32;
      break;
    case ir::Type::Kind::LongLong:
    case ir::Type::Kind::ULongLong:
      bits = 64;
      break;
    default:
      return std::nullopt;
    }
  }
  bool uns = t->kind == ir::Type::Kind::UChar || t->kind == ir::Type::Kind::UShort ||
             t->kind == ir::Type::Kind::UInt || t->kind == ir::Type::Kind::ULong ||
             t->kind == ir::Type::Kind::ULongLong;
  if (uns) {
    if (bits >= 64)
      return IntRange{true, 0, LLONG_MAX}; // 2^64-1 exceeds long long
    return IntRange{true, 0, (1LL << bits) - 1};
  }
  if (bits >= 64)
    return IntRange{true, LLONG_MIN, LLONG_MAX};
  return IntRange{true, -(1LL << (bits - 1)), (1LL << (bits - 1)) - 1};
}

void checkCastSite(const ir::Node& n, Ctx& ctx) {
  if (n.kids.empty())
    return;
  const ir::Node* operand = unwrapNode(n.kids.front());
  if (!operand)
    return;
  auto r = exprRange(*operand, ctx);
  auto tr = targetRange(n.type);
  if (!r || !tr || r->isEmpty() || tr->isEmpty())
    return;
  if (r->lo >= tr->lo && r->hi <= tr->hi)
    return; // fits
  ctx.events.push_back(makeEvent(ctx, "trunc", "", r->toString() + " -> " + tr->toString(), n.loc));
  Defect d;
  d.checker.id = "KGM-INT-003";
  d.checker.name = "TRUNCATED_CONVERSION";
  d.taxonomy.cwe = {197};
  d.integrity = 3; // range proof
  d.impact = Impact::Medium;
  d.location.file = n.loc.file;
  d.location.line = static_cast<int>(n.loc.line);
  d.location.column = static_cast<int>(n.loc.col);
  d.function = ctx.fn->name;
  std::string spelling = n.type ? n.type->spelling : std::string("?");
  d.notes.push_back("conversion to '" + spelling + "' (range " + tr->toString() + ") from range " +
                    r->toString() + " — value truncated");
  ctx.defects.push_back(std::move(d));
}

void walk(const ir::Node& n, Ctx& ctx) {
  // Range propagation (no early return: subtrees still need the
  // Cast-site scan).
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
  }
  // Explicit cast site.
  if (n.kind == ir::Node::Kind::Cast)
    checkCastSite(n, ctx);
  for (ir::Node* k : n.kids) {
    if (k)
      walk(*k, ctx);
  }
}

} // namespace

TruncatedConversionChecker::TruncatedConversionChecker() {
  meta_.id = "KGM-INT-003";
  meta_.name = "TRUNCATED_CONVERSION";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "int";
  meta_.engine = EngineKind::Symbolic;
  meta_.integrity = 3;
  meta_.impact = Impact::Medium;
  meta_.defaultEnabled = true;
}

std::vector<Defect> TruncatedConversionChecker::analyzeFunction(const ir::Node& fn,
                                                                AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty()) {
      // Parameters: untracked ranges (silent unless assigned).
    }
  }
  walk(fn, ctx);
  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers