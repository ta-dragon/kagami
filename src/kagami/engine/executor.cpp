// src/kagami/engine/executor.cpp  Esymbolic executor implementation.
//
// Spec trace: 02-architecture §4, §4.2; impl 0003 T-12/T-13.

#include "engine/executor.h"

#include "midend/int_walk.h"
#include "midend/value.h"

#include <algorithm>
#include <climits>

namespace kagami::engine {

namespace {

const ir::Node* unwrap(const ir::Node* n) { return midend::unwrapExpr(n); }

/// Type of a constant; plain int / long long when the IR gave none.
midend::IntType typeOfConst(const SymValue& v) {
  if (v.type)
    return *v.type;
  const bool small = v.constVal >= INT_MIN && v.constVal <= INT_MAX;
  return midend::IntType{small ? 32u : 64u, true, false};
}

SymValue constValue(long long bits, midend::IntType type) {
  SymValue v;
  v.kind = SymValue::Kind::Const;
  v.constVal = bits;
  v.type = type;
  const bool huge = !type.isSigned && type.width >= 64 && bits < 0; // above LLONG_MAX
  v.expr = huge ? std::to_string(static_cast<unsigned long long>(bits)) : std::to_string(bits);
  if (!huge)
    v.range = midend::rangeOf(bits); // T-19
  return v;
}

SymValue symbolic(std::string expr) {
  SymValue v;
  v.kind = SymValue::Kind::Symbolic;
  v.expr = std::move(expr);
  return v;
}

/// Convert a value on assignment / cast to the given IR type. Pointers and
/// other non-arithmetic types keep the value; floating types are not modeled.
SymValue convertTo(SymValue v, const ir::Type* type) {
  const auto t = midend::intTypeOf(type);
  if (!t) {
    const ir::Type* c = midend::stripSugar(type);
    if (c &&
        (c->kind == ir::Type::Kind::Float || c->kind == ir::Type::Kind::Double ||
         c->kind == ir::Type::Kind::LongDouble) &&
        v.isConst())
      return symbolic("(double) " + v.expr);
    return v;
  }
  if (v.isConst())
    return constValue(midend::normalizeInt(static_cast<unsigned long long>(v.constVal), *t), *t);
  return v;
}

/// Storage key of an assignable variable: a plain variable, or a member of
/// the current object ("this->m"). Empty otherwise.
std::string variableKey(const ir::Node* n) {
  const ir::Node* u = unwrap(n);
  if (!u || u->name.empty())
    return {};
  if (u->kind == ir::Node::Kind::DeclRef)
    return u->name;
  if (u->kind == ir::Node::Kind::MemberRef) {
    const ir::Node* base = u->kids.empty() ? nullptr : unwrap(u->kids.front());
    if (!base || base->name == "CXXThisExpr") // implicit or explicit this
      return "this->" + u->name;
  }
  return {};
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
        vars[n.name] = convertTo(eval(*unwrap(n.kids.front()), vars), n.type);
      }
      break;
    }
    case ir::Node::Kind::Binary:
    case ir::Node::Kind::Unary: {
      // Inc/Dec (T-19): computed like `x += 1`.
      if ((n.opSpelling == "++" || n.opSpelling == "--") && !n.kids.empty()) {
        const std::string key = variableKey(n.kids.front());
        if (!key.empty()) {
          const ir::Node* lhs = unwrap(n.kids.front());
          auto it = vars.find(key);
          const SymValue old = it != vars.end() ? it->second : symbolic(lhs->name);
          const SymValue one = constValue(1, midend::IntType{32, true, false});
          const std::string op = n.opSpelling.substr(0, 1);
          vars[key] = convertTo(binary(op, old, one, "(" + old.expr + " " + op + " 1)"), lhs->type);
        }
        break; // no further descent needed
      }
      if (midend::isAssignOpSpelling(n.opSpelling) && !n.kids.empty()) {
        const ir::Node* lhs = unwrap(n.kids[0]);
        const std::string key = variableKey(lhs);
        if (!key.empty()) {
          if (!budget_.exhausted() && n.kids.size() >= 2) {
            SymValue value = eval(*unwrap(n.kids[1]), vars);
            if (n.opSpelling != "=") { // compound: combine with the old value
              std::string op = n.opSpelling;
              op.pop_back();
              auto it = vars.find(key);
              const SymValue old = it != vars.end() ? it->second : symbolic(lhs->name);
              value = binary(op, old, value, "(" + old.expr + " " + op + " " + value.expr + ")");
            }
            vars[key] = convertTo(value, lhs->type);
          }
        } else if (lhs && lhs->kind == ir::Node::Kind::MemberRef && !lhs->name.empty() &&
                   !lhs->kids.empty() && n.kids.size() >= 2) {
          // Field store (T-16): p->f = v.
          SymValue base = eval(*unwrap(lhs->kids.front()), vars);
          if (isHeapToken(base)) {
            HeapObject& obj = heap_[base.expr];
            SymValue value = eval(*unwrap(n.kids[1]), vars);
            if (n.opSpelling != "=") { // compound: combine with the old value
              std::string op = n.opSpelling;
              op.pop_back();
              auto f = obj.fields.find(lhs->name);
              const SymValue old = f != obj.fields.end()
                                       ? f->second
                                       : symbolic("(" + base.expr + "." + lhs->name + ")");
              value = binary(op, old, value, "(" + old.expr + " " + op + " " + value.expr + ")");
            }
            obj.fields[lhs->name] = convertTo(value, lhs->type);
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
      // Interproc out args (T-17): known callee → bind params, apply
      // `*p = v` stores through &x arguments.
      if (options_.interproc && interprocDepth_ == 0 && !callee.empty()) {
        const ir::Node* calleeNode = findCallee(callee);
        if (calleeNode) {
          std::vector<std::string> params = paramNames(*calleeNode);
          SymState cvars;
          size_t idx = 0;
          bool seenCallee = false;
          for (ir::Node* k : n.kids) {
            const ir::Node* u = unwrap(k);
            if (!u)
              continue;
            if (!seenCallee && u->kind == ir::Node::Kind::DeclRef) {
              seenCallee = true;
              continue;
            }
            if (idx < params.size())
              cvars[params[idx]] = convertTo(eval(*u, vars), paramType(*calleeNode, idx));
            ++idx;
          }
          idx = 0;
          seenCallee = false;
          for (ir::Node* k : n.kids) {
            const ir::Node* u = unwrap(k);
            if (!u)
              continue;
            if (!seenCallee && u->kind == ir::Node::Kind::DeclRef) {
              seenCallee = true;
              continue;
            }
            if (idx < params.size() && u->kind == ir::Node::Kind::Unary && u->opSpelling == "&" &&
                !u->kids.empty()) {
              const ir::Node* tgt = unwrap(u->kids.front());
              if (tgt && tgt->kind == ir::Node::Kind::DeclRef && !tgt->name.empty()) {
                const ir::Node* store = findOutStoreIn(*calleeNode, params[idx]);
                if (store && store->kids.size() >= 2) {
                  ++interprocDepth_;
                  SymValue val = eval(*unwrap(store->kids[1]), cvars);
                  --interprocDepth_;
                  vars[tgt->name] = val;
                }
              }
            }
            ++idx;
          }
        }
      }
      break;
    }
    case ir::Node::Kind::Return: {
      // Record the returned value as "return" (checker-readable).
      if (!n.kids.empty())
        vars["return"] =
            convertTo(eval(*unwrap(n.kids[0]), vars), fn_.type ? fn_.type->returnType : nullptr);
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

  // --- Interprocedural v0 (T-17) -------------------------------------------

  /// Callee parameter names, in declaration order.
  static std::vector<std::string> paramNames(const ir::Node& fn) {
    std::vector<std::string> out;
    for (ir::Node* k : fn.kids) {
      if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty())
        out.push_back(k->name);
    }
    return out;
  }

  static const ir::Type* paramType(const ir::Node& fn, size_t index) {
    size_t i = 0;
    for (ir::Node* k : fn.kids) {
      if (k && k->kind == ir::Node::Kind::ParmVar && !k->name.empty() && i++ == index)
        return k->type;
    }
    return nullptr;
  }

  /// The callee body writes one of its parameters (the summary would see the
  /// stale argument value).
  static bool writesAny(const ir::Node& n, const std::vector<std::string>& names) {
    const bool write =
        (n.kind == ir::Node::Kind::Binary && midend::isAssignOpSpelling(n.opSpelling)) ||
        (n.kind == ir::Node::Kind::Unary && (n.opSpelling == "++" || n.opSpelling == "--"));
    if (write && !n.kids.empty() &&
        std::find(names.begin(), names.end(), variableKey(n.kids[0])) != names.end())
      return true;
    for (ir::Node* k : n.kids) {
      if (k && writesAny(*k, names))
        return true;
    }
    return false;
  }

  /// Return expression of a simple single-return function (no control
  /// flow in the body). nullptr otherwise (conservative).
  static const ir::Node* findReturnExpr(const ir::Node& fn) {
    for (ir::Node* k : fn.kids) {
      if (!k || k->kind != ir::Node::Kind::Compound)
        continue;
      const ir::Node* ret = nullptr;
      int count = 0;
      for (ir::Node* s : k->kids) {
        if (!s)
          continue;
        switch (s->kind) {
        case ir::Node::Kind::If:
        case ir::Node::Kind::While:
        case ir::Node::Kind::DoWhile:
        case ir::Node::Kind::For:
        case ir::Node::Kind::Switch:
        case ir::Node::Kind::Goto:
          return nullptr; // control flow → no summary
        case ir::Node::Kind::Return:
          ++count;
          ret = s;
          break;
        default:
          break;
        }
      }
      if (count == 1 && ret && !ret->kids.empty())
        return ret->kids.front();
    }
    return nullptr;
  }

  /// Find `*p = ...` in the callee subtree (out-param store, v0).
  static const ir::Node* findOutStoreIn(const ir::Node& n, const std::string& p) {
    if (n.kind == ir::Node::Kind::Binary && n.opSpelling == "=" && n.kids.size() >= 2) {
      const ir::Node* lhs = unwrap(n.kids[0]);
      if (lhs && lhs->kind == ir::Node::Kind::Unary && lhs->opSpelling == "*" &&
          !lhs->kids.empty()) {
        const ir::Node* tgt = unwrap(lhs->kids.front());
        if (tgt && tgt->kind == ir::Node::Kind::DeclRef && tgt->name == p)
          return &n;
      }
    }
    for (ir::Node* k : n.kids) {
      if (!k)
        continue;
      if (const ir::Node* r = findOutStoreIn(*k, p))
        return r;
    }
    return nullptr;
  }

  /// Known-callee lookup (T-17).
  const ir::Node* findCallee(const std::string& name) const {
    if (!options_.interproc)
      return nullptr;
    auto it = options_.interproc->find(name);
    if (it == options_.interproc->end() || !it->second ||
        it->second->kind != ir::Node::Kind::Function)
      return nullptr;
    return it->second;
  }

  SymValue eval(const ir::Node& e, SymState& vars) {
    return evalValue(midend::extractValue(e), vars);
  }

  SymValue evalValue(const midend::Value& v, SymState& vars) {
    SymValue out;
    switch (v.kind) {
    case midend::Value::Kind::Literal: {
      // Integer literal → constant when fully parseable.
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
      const auto type = midend::intTypeOf(v.type);
      if (v.text == "true" || v.text == "false")
        return constValue(v.text == "true", type.value_or(midend::IntType{8, false, true}));
      if (numeric) {
        SymValue num;
        num.constVal = iv;
        num.type = type;
        return constValue(iv, typeOfConst(num));
      }
      return symbolic(v.text);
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
        if (v.text == "=" || v.text == ",")
          return v.text == "=" ? convertTo(b, v.type) : b;
        std::string op = v.text;
        if (midend::isAssignOpSpelling(op))
          op.pop_back();
        SymValue r = binary(op, a, b, midend::valueToString(v));
        return midend::isAssignOpSpelling(v.text) ? convertTo(r, v.type) : r;
      }
      if (v.ops.size() == 1) {
        SymValue a = evalValue(v.ops[0], vars);
        // Inc/Dec as expression (T-19): the postfix value is the operand
        // value; execStmt's descent applies the side effect. (v0: prefix
        // treated the same — a documented limitation.)
        if (v.text == "++" || v.text == "--")
          return a;
        if (a.isConst() && (v.text == "-" || v.text == "!" || v.text == "~" || v.text == "+")) {
          const auto f = midend::foldUnary(v.text, a.constVal, typeOfConst(a));
          if (f.value)
            return constValue(*f.value, f.type);
        }
        out = symbolic(midend::valueToString(v));
        if (a.range && v.text == "-")
          out.range = midend::rangeUnary(v.text, *a.range).range; // T-19
        return out;
      }
      return symbolic(midend::valueToString(v));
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
          const midend::IntType intType{32, true, false};
          const long long x =
              midend::normalizeInt(static_cast<unsigned long long>(a.constVal), intType);
          if (x >= 0)
            return constValue(x, intType);
          const auto f = midend::foldUnary("-", x, intType);
          if (f.value)
            return constValue(*f.value, intType);
          return symbolic(midend::valueToString(v)); // abs(INT_MIN) is undefined
        }
      }
      // Interproc v0 (T-17): known same-TU callee, single level
      // (nested calls stay symbolic → cycle-safe).
      if (interprocDepth_ == 0) {
        const ir::Node* calleeNode = findCallee(v.text);
        if (calleeNode) {
          std::vector<std::string> params = paramNames(*calleeNode);
          SymState cvars;
          for (size_t i = 0; i < params.size(); ++i) {
            // Arguments are evaluated in the caller's environment.
            if (i < v.ops.size())
              cvars[params[i]] = convertTo(evalValue(v.ops[i], vars), paramType(*calleeNode, i));
            else
              cvars[params[i]] = symbolic(params[i]);
          }
          ++interprocDepth_;
          // Out args: &x argument + `*p = v` store in the callee.
          for (size_t i = 0; i < params.size() && i < v.ops.size(); ++i) {
            const midend::Value& arg = v.ops[i];
            if (arg.kind == midend::Value::Kind::Op && arg.text == "&" && !arg.ops.empty() &&
                arg.ops[0].kind == midend::Value::Kind::Symbol) {
              const ir::Node* store = findOutStoreIn(*calleeNode, params[i]);
              if (store && store->kids.size() >= 2) {
                SymValue val = eval(*unwrap(store->kids[1]), cvars);
                vars[arg.ops[0].text] = val;
              }
            }
          }
          const ir::Node* ret = findReturnExpr(*calleeNode);
          if (ret && !writesAny(*calleeNode, params)) {
            SymValue rv = convertTo(eval(*unwrap(ret), cvars),
                                    calleeNode->type ? calleeNode->type->returnType : nullptr);
            --interprocDepth_;
            return rv;
          }
          --interprocDepth_;
          // void callee → opaque symbolic below.
        }
      }
      // Unknown callee: symbolic rendering "(name args...)".
      out.kind = SymValue::Kind::Symbolic;
      out.expr = midend::valueToString(v);
      return out;
    }
    case midend::Value::Kind::Member: {
      // Field load (T-16): p->f → heap object field; unset → "(heapN.f)".
      // A member without a base expression belongs to the implicit `this`.
      if (v.ops.empty() || v.ops[0].kind == midend::Value::Kind::Unknown) {
        auto it = vars.find("this->" + v.text);
        if (it != vars.end())
          return it->second;
        return symbolic("this->" + v.text);
      }
      {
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
    case midend::Value::Kind::Cast: {
      if (v.ops.empty())
        break;
      const SymValue a = evalValue(v.ops.back(), vars);
      if (a.isConst() || isHeapToken(a))
        return convertTo(a, v.type);
      break;
    }
    case midend::Value::Kind::Index:
    case midend::Value::Kind::Unknown:
      break;
    }
    out.kind = SymValue::Kind::Symbolic;
    out.expr = midend::valueToString(v);
    return out;
  }

  /// a op b with C conversions; symbolic `text` when not a defined constant.
  static SymValue binary(const std::string& op, const SymValue& a, const SymValue& b,
                         std::string text) {
    if (a.isConst() && b.isConst()) {
      const auto f = midend::foldBinary(op, a.constVal, typeOfConst(a), b.constVal, typeOfConst(b));
      if (f.value)
        return constValue(*f.value, f.type);
    }
    SymValue out = symbolic(std::move(text));
    // Range propagation (T-19): + - * / %; overflow saturates the interval.
    if (a.range && b.range)
      out.range = midend::rangeBinaryOp(op, *a.range, *b.range).range;
    return out;
  }

  const midend::Cfg& cfg_;
  const ir::Node& fn_;
  analysis::AnalysisBudget& budget_;
  ExecutorOptions options_;
  unsigned heapCounter_ = 0; ///< malloc/calloc token counter (T-15)
  HeapModel heap_;           ///< heap model (T-16, executor-global v0)
  int interprocDepth_ = 0;   ///< interproc nesting guard (T-17)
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
