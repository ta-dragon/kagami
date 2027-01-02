// src/kagami/checkers/int_overflow.cpp — KGM-INT-001 implementation.

#include "checkers/int_overflow.h"

#include "checkers/index_checks.h"

#include "checkers/path_values.h"
#include "checkers/taint_values.h"
#include "midend/int_type.h"

#include <algorithm>
#include <climits>

namespace kagami::checkers {

IntOverflowChecker::IntOverflowChecker()
    : PathChecker("KGM-INT-001", "INTEGER_OVERFLOW", "int", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::Medium) {}

namespace {

using K = ir::Node::Kind;

std::optional<midend::IntType> typeOfExpr(const ir::Node* n) {
  while (n && !n->type && n->kids.size() == 1)
    n = n->kids.front();
  return n ? midend::intTypeOf(n->type) : std::nullopt;
}

bool isComparison(const std::string& op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

/// The first corner of the operand bounds whose result leaves `type`.
std::optional<midend::IntRange> overflow(const std::string& op, const Bounds& a, const Bounds& b,
                                         midend::IntType type) {
  using Side = std::optional<long long>;
  if (op == "/" || op == "%") { // only the minimum divided by -1
    const long long min = midend::typeRange(type).lo;
    if (a.lo != min || !(b.lo == -1 || b.hi == -1))
      return std::nullopt;
    return midend::rangeBinaryOp("-", midend::rangeOf(0), midend::rangeOf(min)).range;
  }
  std::vector<std::pair<Side, Side>> corners;
  if (op == "+")
    corners = {{a.hi, b.hi}, {a.lo, b.lo}};
  else if (op == "-")
    corners = {{a.hi, b.lo}, {a.lo, b.hi}};
  else
    corners = {{a.hi, b.hi}, {a.lo, b.lo}, {a.lo, b.hi}, {a.hi, b.lo}};
  for (const auto& [x, y] : corners) {
    if (!x || !y)
      continue;
    const auto r = midend::rangeBinaryOp(op, midend::rangeOf(*x), midend::rangeOf(*y));
    if (r.overflow || !midend::fitsType(r.range, type))
      return r.range;
  }
  return std::nullopt;
}

/// `x < limit / y` held on this path, for one of the two factors.
bool boundedByQuotient(const engine::Context& context, const engine::Value& x,
                       const engine::Value& y) {
  const auto same = [](const engine::Value& a, const engine::Value& b) {
    return a.kind == b.kind && a.id == b.id && a.bits == b.bits;
  };
  for (const engine::Relation& r : context.state().relations) {
    if (r.op == 0)
      continue;
    // `a < b` found false says b <= a.
    const engine::Value& low = r.truth ? r.a : r.b;
    const engine::Value& high = r.truth ? r.b : r.a;
    if (!high.isSym())
      continue;
    const engine::SymInfo& q = context.universe().sym(high.id);
    if (q.op == "/" && q.args.size() == 2 &&
        ((same(low, x) && same(q.args[1], y)) || (same(low, y) && same(q.args[1], x))))
      return true;
  }
  return false;
}

/// `x <= (limit - d) / k` held on this path, so `x * k + d` stays below `limit`.
bool boundedForDigit(const engine::Context& context, const engine::Value& product,
                     const engine::Value& d, midend::IntType type) {
  const auto info = [&](const engine::Value& v, const char* op) -> const engine::SymInfo* {
    if (!v.isSym())
      return nullptr;
    const engine::SymInfo& i = context.universe().sym(v.id);
    return i.op == op && i.args.size() == 2 ? &i : nullptr;
  };
  const auto same = [](const engine::Value& a, const engine::Value& b) {
    return a.kind == b.kind && a.id == b.id && a.bits == b.bits;
  };
  const engine::SymInfo* times = info(product, "*");
  if (!times)
    return false;
  for (const engine::Relation& r : context.state().relations) {
    if (r.op == 0)
      continue;
    const engine::Value& low = r.truth ? r.a : r.b;
    const engine::SymInfo* quotient = info(r.truth ? r.b : r.a, "/");
    const engine::SymInfo* room = quotient ? info(quotient->args[0], "-") : nullptr;
    if (!room || room->args[0].kind != engine::Value::Kind::Int ||
        room->args[0].bits > midend::typeRange(type).hi || !same(room->args[1], d))
      continue;
    const engine::Value& k = quotient->args[1];
    if ((same(times->args[0], low) && same(times->args[1], k)) ||
        (same(times->args[1], low) && same(times->args[0], k)))
      return true;
  }
  return false;
}

/// The input a number was computed from, when it can carry it past a limit:
/// characters are too small for that in an int.
std::optional<engine::Taint> input(const engine::Context& context, const engine::Value& v) {
  // Input by the look of the code does not say that a computation overflows.
  auto t = context.taintOf(v);
  if (t && t->has(engine::Taint::kGuessed))
    return std::nullopt;
  return t;
}

/// `-u` of an unsigned number: the wrap-around is what was asked for.
bool negatesUnsigned(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
    n = n->kids.front();
  if (!n || n->kind != K::Unary || n->opSpelling != "-")
    return false;
  const auto type = typeOfExpr(n);
  return type && !type->isSigned;
}

/// An unsigned 64-bit number goes twice as far as the ranges here: a sum or a
/// product of numbers which have a limit fits when the limits say so.
bool fitsUnsigned64(const std::string& op, const Reach& a, const Reach& b) {
  const auto limited = [](const Reach& r) {
    return r.lo && r.hi && *r.lo >= 0 && *r.hi < LLONG_MAX && !r.above && !r.below;
  };
  if ((op != "+" && op != "*") || !limited(a) || !limited(b))
    return false;
  return op == "+" || !*b.hi ||
         static_cast<unsigned long long>(*a.hi) <=
             ULLONG_MAX / static_cast<unsigned long long>(*b.hi);
}

/// Report that input, or rand(), may leave `type`.
void tainted(engine::Context& context, analysis::Defect defect, const ir::Node* n,
             const engine::Taint& taint, const Reach& r, midend::IntType type,
             const std::string& symbol) {
  const midend::IntRange limits = midend::typeRange(type);
  const bool above = r.above || (r.hi && *r.hi > limits.hi);
  const bool below = r.below || (r.lo && *r.lo < limits.lo);
  if (!above && !below)
    return;
  engine::Context::Report report;
  report.defect = std::move(defect);
  report.defect.taxonomy.cwe = {above ? 190 : 191};
  report.sink = n;
  report.eventKind = above ? "overflow" : "underflow";
  report.symbol = symbol.empty() ? "?" : symbol;
  report.value = r.str();
  report.decls = declsOf(*n);
  describeSource(report, taint,
                 std::string("is computed with, and no check keeps the result ") +
                     (above ? "below the maximum" : "above the minimum") + " of its type");
  context.report(std::move(report));
}

/// `char r = data + 1;`: computed wider, stored past the limits.
void taintedStore(engine::Context& context, analysis::Defect defect,
                  const engine::OperatorEvent& event) {
  const auto target = midend::intTypeOf(event.convertTo);
  const engine::Value& v = event.lhs;
  if (!target || target->isBool || !v.isSym())
    return;
  const engine::SymInfo& info = context.universe().sym(v.id);
  if (!info.interned || info.args.size() != 2 || !info.type ||
      (info.op != "+" && info.op != "-" && info.op != "*") || info.type->width <= target->width)
    return;
  const auto taint = input(context, v);
  if (!taint || taint->has(engine::Taint::kCharacter))
    return;
  Reach r = reachOf(context, v);
  // An implicit conversion may keep every bit: up to the unsigned maximum.
  midend::IntType fits = *target;
  // A sum may be a byte put together from two halves; a product is not.
  if (event.node->kind != K::Cast && info.op != "*" && r.lo && *r.lo >= 0)
    fits.isSigned = false;
  tainted(context, std::move(defect), event.node, *taint, r, fits, context.targetName(*event.node));
}

} // namespace

void IntOverflowChecker::onOperator(engine::Context& context, const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  if (!n || !settled(context, *event.node))
    return;
  if (event.convertTo) {
    taintedStore(context, defect(190, "INT32-C"), event);
    return;
  }
  if (n->kids.empty())
    return;
  std::string op = n->opSpelling;
  if (isComparison(op))
    return;
  Bounds a = boundsOf(context, event.lhs), b;
  std::optional<midend::IntType> type;
  if (n->kind == K::Binary && n->kids.size() == 2) {
    const bool compound = op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=";
    if (compound) {
      op.pop_back();
      const auto ta = typeOfExpr(n->kids[0]), tb = typeOfExpr(n->kids[1]);
      if (ta && tb)
        type = midend::commonType(*ta, *tb);
    } else {
      type = typeOfExpr(n);
    }
    b = boundsOf(context, event.rhs);
  } else if (n->kind == K::Unary) {
    const auto operand = typeOfExpr(n->kids.front());
    if (operand)
      type = midend::promoteType(*operand);
    if (op == "++" || op == "--") {
      op = op.substr(0, 1);
      b = {1, 1};
    } else if (op == "-") {
      b = a;
      a = {0, 0};
    } else {
      return;
    }
  }
  if (!type || (op != "+" && op != "-" && op != "*" && op != "/" && op != "%"))
    return;
  if (op == "*" && n->kind == K::Binary && boundedByQuotient(context, event.lhs, event.rhs))
    return;
  if (op == "+" && n->kind == K::Binary && boundedForDigit(context, event.lhs, event.rhs, *type))
    return;
  // A number from input has the bounds its checks gave it, which the taint
  // logic below reads; a bound the path merely mentions is no value it takes.
  const auto wide = [&](const engine::Value& v) {
    const auto t = input(context, v);
    return t && !t->has(engine::Taint::kCharacter | engine::Taint::kByte);
  };
  const bool tainted_operand = wide(event.lhs) || (n->kind == K::Binary && wide(event.rhs));
  // Unsigned arithmetic wraps by definition: only input makes that a defect.
  const auto result = type->isSigned && !tainted_operand ? overflow(op, a, b, *type) : std::nullopt;
  if (!result) {
    // Nothing shows an overflow; for a number from outside nothing must.
    if (op != "+" && op != "-" && op != "*")
      return;
    const bool negate = n->kind == K::Unary && op == "-" && n->opSpelling == "-";
    const bool step = n->kind == K::Unary && !negate;
    auto taint = input(context, event.lhs);
    const auto second = step || n->kind == K::Unary ? std::nullopt : input(context, event.rhs);
    if (second)
      taint = taint ? engine::mergeTaint(*taint, *second) : *second;
    if (!taint || taint->has(engine::Taint::kCharacter | engine::Taint::kByte))
      return;
    midend::IntType in = *type;
    if (step) { // `c++` stores into the operand
      if (const auto operand = typeOfExpr(n->kids.front()))
        in = *operand;
    }
    // An unsigned 64-bit number read as signed has no range here.
    const auto reread = [&](const engine::Value& v) {
      if (!v.isSym() || !type->isSigned)
        return false;
      const auto t = context.intType(v);
      return t && !t->isSigned && t->width >= 64;
    };
    if (reread(event.lhs) || (!step && !negate && reread(event.rhs)))
      return;
    Reach x = reachOf(context, event.lhs), y;
    if (negate) {
      y = x;
      x = {0, 0};
    } else {
      y = step ? Reach{1, 1} : reachOf(context, event.rhs);
    }
    // A choice of sign (`x * -1`) leaves the magnitude as it was.
    const auto sign = [](const Reach& r) {
      return r.lo && r.hi && *r.lo >= -1 && *r.hi <= 1 && !r.below && !r.above;
    };
    if (op == "*" && (sign(x) || sign(y)))
      return;
    // `-u` and arithmetic on it (`-u - 1`) wrap on purpose.
    if (!type->isSigned && (negate || std::any_of(n->kids.begin(), n->kids.end(), negatesUnsigned)))
      return;
    const Reach left = reachConverted(x, *type), right = reachConverted(y, *type);
    if (!type->isSigned && type->width >= 64 && fitsUnsigned64(op, left, right))
      return;
    tainted(context, defect(190, "INT32-C"), n, *taint, reachBinary(op, left, right), in,
            context.targetName(*n));
    return;
  }

  engine::Context::Report r;
  r.defect = defect(190, "INT33-C");
  r.defect.taxonomy.standards.push_back({"MISRA C++", {"0-1-1"}});
  r.defect.taxonomy.standards.push_back({"MISRA C", {"10.8"}});
  r.defect.notes.push_back("demonstrable signed overflow: " + result->toString());
  r.sink = n;
  r.eventKind = "overflow";
  r.symbol = context.targetName(*n);
  if (r.symbol.empty())
    r.symbol = "?";
  r.value = result->toString();
  r.decls = declsOf(*n);
  context.report(std::move(r));
}

std::vector<analysis::AnalysisResult>
IntOverflowChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                           analysis::AnalysisBudget&) {
  return indexMistakes(tu, IndexRule::Wraps, defect(190));
}

} // namespace kagami::checkers
