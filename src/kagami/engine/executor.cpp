// src/kagami/engine/executor.cpp  Eexecutor skeleton implementation.
//
// Spec trace: 02-architecture §4; impl 0003 T-12.

#include "engine/executor.h"

#include "midend/value.h"

namespace kagami::engine {

namespace {

bool isAssignOp(const std::string& op) {
  static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
  for (const char* o : kOps) {
    if (op == o)
      return true;
  }
  return false;
}

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

/// Constant folding; false when not foldable.
bool fold(const std::string& op, long long a, long long b, long long& out) {
  if (op == "+") {
    out = a + b;
    return true;
  }
  if (op == "-") {
    out = a - b;
    return true;
  }
  if (op == "*") {
    out = a * b;
    return true;
  }
  if (op == "/" || op == "%") {
    if (b == 0)
      return false; // div by zero ↁEsymbolic (checker: T-21)
    out = (op == "/") ? a / b : a % b;
    return true;
  }
  if (op == "&") {
    out = a & b;
    return true;
  }
  if (op == "|") {
    out = a | b;
    return true;
  }
  if (op == "^") {
    out = a ^ b;
    return true;
  }
  if (op == "<<" || op == ">>") {
    if (b < 0 || b >= 64)
      return false; // shift ≥ width ↁEsymbolic (checker: T-40)
    out = (op == "<<") ? (a << b) : (a >> b);
    return true;
  }
  return false;
}

class Executor {
 public:
  Executor(const midend::Cfg& cfg, const ir::Node& fn, analysis::AnalysisBudget& budget)
      : cfg_(cfg), fn_(fn), budget_(budget) {}

  ExecResult run() {
    ExecResult result;
    if (cfg_.blocks.empty() || fn_.kind != ir::Node::Kind::Function)
      return result;

    // Initial state: params are opaque symbols.
    for (ir::Node* k : fn_.kids) {
      if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty()) {
        SymValue v;
        v.kind = SymValue::Kind::Symbolic;
        v.expr = k->name;
        state_[k->name] = v;
      }
    }

    // Worklist: block ids, visited once (v0: each block interpreted with
    // one state; branch splitting arrives with T-13).
    std::vector<bool> visited(cfg_.blocks.size(), false);
    std::vector<unsigned> worklist{0};
    while (!worklist.empty() && !budget_.exhausted()) {
      unsigned b = worklist.back();
      worklist.pop_back();
      if (b >= cfg_.blocks.size() || visited[b])
        continue;
      visited[b] = true;
      execBlock(cfg_.blocks[b], result);
      for (const midend::CfgEdge& e : cfg_.blocks[b].succs) {
        if (e.target < cfg_.blocks.size() && !visited[e.target])
          worklist.push_back(e.target);
      }
    }
    result.budgetExhausted = budget_.exhausted();
    result.steps = budget_.stepsUsed;
    result.finalState = state_;
    return result;
  }

 private:
  void execBlock(const midend::CfgBlock& block, ExecResult& result) {
    for (ir::Node* s : block.stmts) {
      if (budget_.exhausted())
        return;
      budget_.consume(); // 1 step per statement (v0 granularity)
      execStmt(*s, result);
    }
  }

  void execStmt(ir::Node& n, ExecResult& result) {
    switch (n.kind) {
    case ir::Node::Kind::Var: {
      if (!n.name.empty() && !n.kids.empty()) {
        if (budget_.exhausted())
          return;
        state_[n.name] = eval(*unwrap(n.kids.front()));
      }
      break;
    }
    case ir::Node::Kind::Binary:
    case ir::Node::Kind::Unary: {
      if (isAssignOp(n.opSpelling) && !n.kids.empty()) {
        const ir::Node* lhs = unwrap(n.kids[0]);
        if (lhs && lhs->kind == ir::Node::Kind::DeclRef && !lhs->name.empty()) {
          if (!budget_.exhausted() && n.kids.size() >= 2) {
            state_[lhs->name] = eval(*unwrap(n.kids[1]));
          }
        }
      }
      break;
    }
    default:
      break;
    }
    for (ir::Node* k : n.kids) {
      if (budget_.exhausted())
        return;
      if (k)
        execStmt(*k, result);
    }
  }

  SymValue eval(const ir::Node& e) {
    midend::Value v = midend::extractValue(e);
    return evalValue(v);
  }

  SymValue evalValue(const midend::Value& v) {
    SymValue out;
    switch (v.kind) {
    case midend::Value::Kind::Literal: {
      // Integer literal ↁEconstant when fully parseable.
      bool numeric = !v.text.empty();
      long long iv = 0;
      if (numeric) {
        try {
          size_t pos = 0;
          iv = std::stoll(v.text, &pos);
          numeric = (pos == v.text.size());
        } catch (...) {
          numeric = false;
        }
      }
      if (numeric) {
        out.kind = SymValue::Kind::Const;
        out.constVal = iv;
        out.expr = v.text;
        return out;
      }
      out.kind = SymValue::Kind::Symbolic;
      out.expr = v.text;
      return out;
    }
    case midend::Value::Kind::Symbol: {
      auto it = state_.find(v.text);
      if (it != state_.end())
        return it->second;
      out.kind = SymValue::Kind::Symbolic;
      out.expr = v.text;
      return out;
    }
    case midend::Value::Kind::Op: {
      if (v.ops.size() == 2) {
        SymValue a = evalValue(v.ops[0]);
        SymValue b = evalValue(v.ops[1]);
        long long r = 0;
        if (a.isConst() && b.isConst() && fold(v.text, a.constVal, b.constVal, r)) {
          out.kind = SymValue::Kind::Const;
          out.constVal = r;
          out.expr = std::to_string(r);
          return out;
        }
      }
      out.kind = SymValue::Kind::Symbolic;
      out.expr = midend::valueToString(v);
      return out;
    }
    case midend::Value::Kind::Cast:
    case midend::Value::Kind::Index:
    case midend::Value::Kind::Member:
    case midend::Value::Kind::Unknown:
      break;
    }
    out.kind = SymValue::Kind::Symbolic;
    out.expr = midend::valueToString(v);
    return out;
  }

  const midend::Cfg& cfg_;
  const ir::Node& fn_;
  analysis::AnalysisBudget& budget_;
  SymState state_;
};

} // namespace

ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget) {
  Executor ex(cfg, fn, budget);
  return ex.run();
}

} // namespace kagami::engine
