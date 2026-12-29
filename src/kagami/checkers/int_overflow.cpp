// src/kagami/checkers/int_overflow.cpp — KGM-INT-001 implementation.

#include "checkers/int_overflow.h"

#include "checkers/path_values.h"
#include "midend/int_type.h"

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

} // namespace

void IntOverflowChecker::onOperator(engine::Context& context, const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  if (event.convertTo || !n || n->kids.empty())
    return;
  if (!settled(context, *event.node))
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
  if (!type || !type->isSigned || (op != "+" && op != "-" && op != "*" && op != "/" && op != "%"))
    return;
  const auto result = overflow(op, a, b, *type);
  if (!result)
    return;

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

} // namespace kagami::checkers
