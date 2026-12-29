// src/kagami/checkers/shift_problem.cpp — KGM-INT-005 implementation.

#include "checkers/shift_problem.h"

#include "checkers/path_values.h"
#include "midend/int_type.h"

namespace kagami::checkers {

ShiftProblemChecker::ShiftProblemChecker()
    : PathChecker("KGM-INT-005", "SHIFT_PROBLEM", "int", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::Medium) {}

void ShiftProblemChecker::onOperator(engine::Context& context, const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  if (event.convertTo || !n || n->kind != ir::Node::Kind::Binary || n->kids.size() != 2)
    return;
  if (!settled(context, *event.node))
    return;
  const std::string& op = n->opSpelling;
  if (op != "<<" && op != ">>" && op != "<<=" && op != ">>=")
    return;
  const ir::Node* left = n->kids[0];
  while (left && !left->type && left->kids.size() == 1)
    left = left->kids.front();
  const auto type = midend::intTypeOf(left ? left->type : nullptr);
  const long long width = type ? midend::promoteType(*type).width : 32;
  const Bounds amount = boundsOf(context, event.rhs);
  // Either bound may show it: `n < 0` has no lower one, `n >= 32` no upper one.
  const bool negative = (amount.lo && *amount.lo < 0) || (amount.hi && *amount.hi < 0);
  const bool big = (amount.lo && *amount.lo >= width) || (amount.hi && *amount.hi >= width);
  if (!negative && !big)
    return;

  engine::Context::Report r;
  r.defect = defect(758);
  r.defect.notes.push_back(negative ? "shift amount range " + amount.str() +
                                          " goes negative (width " + std::to_string(width) + ")"
                                    : "shift amount range " + amount.str() +
                                          " reaches or exceeds width " + std::to_string(width));
  r.sink = n;
  r.eventKind = "shift";
  r.value = negative ? "negative" : "big";
  r.decls = declsOf(*n);
  context.report(std::move(r));
}

} // namespace kagami::checkers
