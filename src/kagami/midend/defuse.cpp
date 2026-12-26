// src/kagami/midend/defuse.cpp — def-use chain builder.
//
// Spec trace: 02-architecture §3.4; impl 0003 T-08.

#include "midend/defuse.h"

namespace kagami::midend {

std::string kindName(DefUseKind k) {
  switch (k) {
  case DefUseKind::Def:
    return "def";
  case DefUseKind::Use:
    break;
  }
  return "use";
}

namespace {

bool isAssignOp(const std::string& op) {
  static const char* kOps[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
  for (const char* o : kOps) {
    if (op == o)
      return true;
  }
  return false;
}

bool isCompoundOp(const std::string& op) { return op != "="; }

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

class Builder {
 public:
  void run(const ir::Node& fn) {
    if (fn.kind != ir::Node::Kind::Function)
      return;
    for (ir::Node* k : fn.kids) {
      if (k && k->kind == ir::Node::Kind::Compound) {
        walk(*k);
        return;
      }
    }
  }

  const std::vector<DefUsePoint>& points() const { return pts_; }

 private:
  void emit(DefUseKind kind, const std::string& sym, const ir::Node* n) {
    pts_.push_back({kind, sym, n});
  }

  void walk(const ir::Node& n) {
    switch (n.kind) {
    case ir::Node::Kind::Var: {
      // Declaration: Def(symbol); initializer walked for uses.
      if (!n.name.empty())
        emit(DefUseKind::Def, n.name, &n);
      for (ir::Node* k : n.kids) {
        if (k)
          walk(*unwrap(k));
      }
      break;
    }
    case ir::Node::Kind::Binary:
    case ir::Node::Kind::Unary: {
      const bool assign = isAssignOp(n.opSpelling);
      size_t start = 0;
      if (assign && n.kids.size() >= 1) {
        const ir::Node* lhs = unwrap(n.kids[0]);
        if (lhs && lhs->kind == ir::Node::Kind::DeclRef && !lhs->name.empty()) {
          emit(DefUseKind::Def, lhs->name, &n);
          if (isCompoundOp(n.opSpelling))
            emit(DefUseKind::Use, lhs->name, &n); // r *= n reads r
          start = 1;                              // LHS handled; walk the RHS only
        }
      }
      for (size_t i = start; i < n.kids.size(); ++i) {
        if (n.kids[i])
          walk(*unwrap(n.kids[i]));
      }
      break;
    }
    case ir::Node::Kind::DeclRef: {
      if (!n.name.empty())
        emit(DefUseKind::Use, n.name, &n);
      break;
    }
    default: {
      for (ir::Node* k : n.kids) {
        if (k)
          walk(*unwrap(k));
      }
      break;
    }
    }
  }

  std::vector<DefUsePoint> pts_;
};

} // namespace

std::vector<DefUsePoint> buildDefUse(const ir::Node& fn) {
  Builder b;
  b.run(fn);
  return b.points();
}

std::vector<DefUsePoint> defUseChain(const ir::Node& fn, std::string_view symbol) {
  std::vector<DefUsePoint> out;
  for (const DefUsePoint& p : buildDefUse(fn)) {
    if (p.symbol == symbol)
      out.push_back(p);
  }
  return out;
}

} // namespace kagami::midend
