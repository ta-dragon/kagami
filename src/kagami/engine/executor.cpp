// src/kagami/engine/executor.cpp  Esymbolic executor implementation.
//
// Spec trace: 02-architecture §4, §4.2; impl 0003 T-12/T-13.

#include "engine/executor.h"

#include "midend/value.h"

#include <algorithm>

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
  // Comparisons / logical ops ↁE0/1 (branch conditions need these).
  if (op == "<") {
    out = a < b ? 1 : 0;
    return true;
  }
  if (op == ">") {
    out = a > b ? 1 : 0;
    return true;
  }
  if (op == "<=") {
    out = a <= b ? 1 : 0;
    return true;
  }
  if (op == ">=") {
    out = a >= b ? 1 : 0;
    return true;
  }
  if (op == "==") {
    out = a == b ? 1 : 0;
    return true;
  }
  if (op == "!=") {
    out = a != b ? 1 : 0;
    return true;
  }
  if (op == "&&") {
    out = (a && b) ? 1 : 0;
    return true;
  }
  if (op == "||") {
    out = (a || b) ? 1 : 0;
    return true;
  }
  return false;
}

struct WorkItem {
  unsigned block = 0;
  PathState path;
};

std::string renderValue(const SymValue& v) {
  return v.isConst() ? std::to_string(v.constVal) : v.expr;
}

SymValue joinValue(const SymValue& a, const SymValue& b) {
  if (a == b)
    return a;
  SymValue top;
  top.kind = SymValue::Kind::Symbolic;
  top.expr = "(" + renderValue(a) + " | " + renderValue(b) + ")";
  return top;
}

class Executor {
 public:
  Executor(const midend::Cfg& cfg, const ir::Node& fn, analysis::AnalysisBudget& budget,
           const ExecutorOptions& options)
      : cfg_(cfg), fn_(fn), budget_(budget), options_(options) {}

  ExecResult run() {
    ExecResult result;
    if (cfg_.blocks.empty() || fn_.kind != ir::Node::Kind::Function)
      return result;

    // Initial path: params are opaque symbols.
    PathState init;
    for (ir::Node* k : fn_.kids) {
      if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty()) {
        SymValue v;
        v.kind = SymValue::Kind::Symbolic;
        v.expr = k->name;
        init.vars[k->name] = v;
      }
    }

    std::vector<WorkItem> wl;
    wl.push_back({0, std::move(init)});
    bool sawSymbolicBranch = false;
    bool merged = false;
    // T-14 join: state arrived at per block; revisits join with it.
    std::map<unsigned, SymState> arrived;
    std::map<unsigned, size_t> pathIdx;       // terminal block → paths index
    std::map<unsigned, unsigned> rejoinCount; // block → join re-executions

    while (!wl.empty()) {
      if (result.pathsExplored >= options_.maxPaths) {
        result.truncated = true;
        break;
      }
      if (budget_.exhausted())
        break; // checked again after the loop for the flag
      WorkItem it = std::move(wl.back());
      wl.pop_back();
      ++result.pathsExplored;

      // Revisit: join with the previously arrived state (T-14).
      auto arr = arrived.find(it.block);
      if (arr != arrived.end()) {
        SymState joined = joinStates(arr->second, it.path.vars);
        if (joined == arr->second)
          continue; // converged duplicate — nothing new
        if (rejoinCount[it.block] >= options_.maxRejoins) {
          result.truncated = true; // join fixed point not reached
          continue;
        }
        ++rejoinCount[it.block];
        arr->second = joined;
        it.path.vars = joined;
        merged = true;
      } else {
        arrived[it.block] = it.path.vars;
      }

      execBlock(it.block, it.path);

      const midend::CfgBlock& blk = cfg_.blocks[it.block];
      if (blk.succs.empty()) {
        auto pi = pathIdx.find(it.block);
        if (pi != pathIdx.end()) {
          result.paths[pi->second].vars = it.path.vars; // update in place
        } else {
          pathIdx[it.block] = result.paths.size();
          result.paths.push_back(std::move(it.path));
        }
        continue;
      }
      for (const midend::CfgEdge& e : blk.succs) {
        if (e.target >= cfg_.blocks.size())
          continue;
        PathState np = it.path;
        // Loop cap: backward edge (target ≤ block) consumes one iteration.
        if (e.target <= it.block) {
          unsigned& cnt = np.loopCounts[e.target];
          if (cnt >= options_.maxLoopIterations) {
            result.truncated = true; // cap hit: back edge not followed
            continue;
          }
          ++cnt;
        }
        // Branch fact: condition text + constant-known evaluation
        // (deduplicated by cond+block across re-forks).
        if (!e.cond.empty()) {
          bool dup = false;
          for (const BranchFact& bf : it.path.branches) {
            if (bf.cond == e.cond && bf.block == it.block) {
              dup = true;
              break;
            }
          }
          if (!dup) {
            BranchFact f;
            f.cond = e.cond;
            f.block = it.block;
            f.constKnown = constKnownAt(fn_, e, it.path.vars);
            if (!f.constKnown)
              sawSymbolicBranch = true;
            np.branches.push_back(std::move(f));
          }
        }
        wl.push_back({e.target, std::move(np)});
      }
    }

    result.steps = budget_.stepsUsed;
    result.budgetExhausted = budget_.exhausted();
    result.merged = merged;
    result.heap = heap_; // snapshot (T-16)

    // v0 integrity (spec 02 §4.2 heuristic):
    //   4 = no symbolic branches followed
    //   3 = at least one symbolic branch followed
    //   2 = path/loop cap truncation (partial exploration)
    //   1 = budget exhausted mid-function
    int integrity = 4;
    if (sawSymbolicBranch)
      integrity = 3;
    if (result.truncated)
      integrity = std::min<int>(integrity, 2);
    if (result.budgetExhausted)
      integrity = 1;
    result.integrity = integrity;

    if (!result.paths.empty())
      result.finalState = result.paths.back().vars;
    return result;
  }

 private:
  /// Was the edge's condition node constant-evaluable? The cond node is
  /// not stored in block stmts (buildIf consumes it), so search the whole
  /// function subtree by location.
  bool constKnownAt(const ir::Node& fn, const midend::CfgEdge& e, SymState& vars) {
    SymValue v;
    if (findCondNode(fn, e.condLoc, v, vars))
      return v.isConst();
    return false;
  }

  bool findCondNode(const ir::Node& n, const ir::SourceLocation& loc, SymValue& out,
                    SymState& vars) {
    if ((n.kind == ir::Node::Kind::Binary || n.kind == ir::Node::Kind::Unary) &&
        n.loc.line == loc.line && n.loc.col == loc.col && n.loc.file == loc.file) {
      out = evalValue(midend::extractValue(n), vars);
      return true;
    }
    for (ir::Node* k : n.kids) {
      if (k && findCondNode(*k, loc, out, vars))
        return true;
    }
    return false;
  }

  void execBlock(unsigned block, PathState& path) {
    for (ir::Node* s : cfg_.blocks[block].stmts) {
      if (budget_.exhausted())
        return;
      budget_.consume(); // 1 step per statement (v0 granularity)
      execStmt(*s, path.vars);
    }
  }

  void execStmt(ir::Node& n, SymState& vars) {
    switch (n.kind) {
    case ir::Node::Kind::Var: {
      if (!n.name.empty() && !n.kids.empty()) {
        if (budget_.exhausted())
          return;
        vars[n.name] = eval(*unwrap(n.kids.front()), vars);
      }
      break;
    }
    case ir::Node::Kind::Binary:
    case ir::Node::Kind::Unary: {
      if (isAssignOp(n.opSpelling) && !n.kids.empty()) {
        const ir::Node* lhs = unwrap(n.kids[0]);
        if (lhs && lhs->kind == ir::Node::Kind::DeclRef && !lhs->name.empty()) {
          if (!budget_.exhausted() && n.kids.size() >= 2) {
            vars[lhs->name] = eval(*unwrap(n.kids[1]), vars);
          }
        } else if (lhs && lhs->kind == ir::Node::Kind::MemberRef && !lhs->name.empty() &&
                   n.kids.size() >= 2) {
          // Field store (T-16): p->f = v.
          SymValue base = eval(*unwrap(lhs->kids.empty() ? nullptr : lhs->kids.front()), vars);
          if (isHeapToken(base)) {
            HeapObject& obj = heap_[base.expr];
            obj.fields[lhs->name] = eval(*unwrap(n.kids[1]), vars);
          }
        }
      }
      break;
    }
    case ir::Node::Kind::Call: {
      // free(p) statement (T-16): mark the heap object freed.
      std::string callee;
      for (ir::Node* k : n.kids) {
        const ir::Node* u = unwrap(k);
        if (u && u->kind == ir::Node::Kind::DeclRef) {
          callee = u->name;
          break;
        }
      }
      if (callee == "free" && n.kids.size() >= 2) {
        SymValue a = eval(*unwrap(n.kids[1]), vars);
        if (isHeapToken(a)) {
          auto h = heap_.find(a.expr);
          if (h != heap_.end())
            h->second.freed = true;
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
        execStmt(*k, vars);
    }
  }

  /// Pointer values naming a heap object ("heapN").
  static bool isHeapToken(const SymValue& v) {
    return !v.isConst() && v.expr.rfind("heap", 0) == 0;
  }

  SymValue eval(const ir::Node& e, SymState& vars) {
    return evalValue(midend::extractValue(e), vars);
  }

  SymValue evalValue(const midend::Value& v, SymState& vars) {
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
      auto it = vars.find(v.text);
      if (it != vars.end())
        return it->second;
      out.kind = SymValue::Kind::Symbolic;
      out.expr = v.text;
      return out;
    }
    case midend::Value::Kind::Op: {
      if (v.ops.size() == 2) {
        SymValue a = evalValue(v.ops[0], vars);
        SymValue b = evalValue(v.ops[1], vars);
        long long r = 0;
        if (a.isConst() && b.isConst() && fold(v.text, a.constVal, b.constVal, r)) {
          out.kind = SymValue::Kind::Const;
          out.constVal = r;
          out.expr = std::to_string(r);
          return out;
        }
      }
      // Unary folding (T-15): - ! ~
      if (v.ops.size() == 1) {
        SymValue a = evalValue(v.ops[0], vars);
        if (a.isConst()) {
          bool ok = false;
          if (v.text == "-") {
            out.constVal = -a.constVal;
            ok = true;
          } else if (v.text == "!") {
            out.constVal = a.constVal == 0 ? 1 : 0;
            ok = true;
          } else if (v.text == "~") {
            out.constVal = ~a.constVal;
            ok = true;
          }
          if (ok) {
            out.kind = SymValue::Kind::Const;
            out.expr = std::to_string(out.constVal);
            return out;
          }
        }
      }
      out.kind = SymValue::Kind::Symbolic;
      out.expr = midend::valueToString(v);
      return out;
    }
    case midend::Value::Kind::Call: {
      // Known function summaries (spec 02 §3.7 v0 subset).
      if (v.text == "malloc" || v.text == "calloc") {
        out.kind = SymValue::Kind::Symbolic;
        out.expr = "heap" + std::to_string(++heapCounter_);
        heap_[out.expr]; // register the object (T-16)
        return out;
      }
      if (v.text == "abs" && v.ops.size() == 1) {
        SymValue a = evalValue(v.ops[0], vars);
        if (a.isConst()) {
          out.kind = SymValue::Kind::Const;
          out.constVal = a.constVal < 0 ? -a.constVal : a.constVal;
          out.expr = std::to_string(out.constVal);
          return out;
        }
      }
      // Unknown callee: symbolic rendering "(name args...)".
      out.kind = SymValue::Kind::Symbolic;
      out.expr = midend::valueToString(v);
      return out;
    }
    case midend::Value::Kind::Member: {
      // Field load (T-16): p->f → heap object field; unset → "(heapN.f)".
      if (!v.ops.empty()) {
        SymValue base = evalValue(v.ops[0], vars);
        if (isHeapToken(base)) {
          auto h = heap_.find(base.expr);
          if (h != heap_.end()) {
            auto f = h->second.fields.find(v.text);
            if (f != h->second.fields.end())
              return f->second;
            out.kind = SymValue::Kind::Symbolic;
            out.expr = "(" + base.expr + "." + v.text + ")";
            return out;
          }
        }
      }
      out.kind = SymValue::Kind::Symbolic;
      out.expr = midend::valueToString(v);
      return out;
    }
    case midend::Value::Kind::Cast:
    case midend::Value::Kind::Index:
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
  ExecutorOptions options_;
  unsigned heapCounter_ = 0; ///< malloc/calloc token counter (T-15)
  HeapModel heap_;           ///< heap model (T-16, executor-global v0)
};

} // namespace

ExecResult executeFunction(const midend::Cfg& cfg, const ir::Node& fn,
                           analysis::AnalysisBudget& budget, const ExecutorOptions& options) {
  Executor ex(cfg, fn, budget, options);
  return ex.run();
}

bool operator==(const SymValue& a, const SymValue& b) {
  return a.kind == b.kind && a.constVal == b.constVal && a.expr == b.expr;
}

SymState joinStates(const SymState& a, const SymState& b) {
  SymState out;
  for (const auto& [name, v] : a)
    out[name] = v;
  for (const auto& [name, v] : b) {
    auto it = out.find(name);
    if (it == out.end())
      out[name] = v;
    else
      it->second = joinValue(it->second, v);
  }
  return out;
}

} // namespace kagami::engine
