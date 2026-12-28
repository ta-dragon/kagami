// src/kagami/midend/int_walk.cpp — see int_walk.h.

#include "midend/int_walk.h"

namespace kagami::midend {

namespace {

using K = ir::Node::Kind;

bool isIncDec(const ir::Node& n) {
  return n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--");
}

/// Name of the variable an expression designates ("" when not a variable).
std::string variableOf(const ir::Node* n) {
  const ir::Node* u = unwrapExpr(n);
  return u && u->kind == K::DeclRef ? u->name : std::string();
}

/// Variables written (or whose address escapes) anywhere below n.
void collectModified(const ir::Node& n, std::set<std::string>& out) {
  const bool writes = (n.kind == K::Binary && isAssignOpSpelling(n.opSpelling)) || isIncDec(n) ||
                      (n.kind == K::Unary && n.opSpelling == "&");
  if (writes && !n.kids.empty()) {
    const std::string name = variableOf(n.kids.front());
    if (!name.empty())
      out.insert(name);
  }
  for (const ir::Node* r : n.refCaptures)
    out.insert(r->name);
  for (const ir::Node* k : n.kids) {
    if (k)
      collectModified(*k, out);
  }
}

void collectDeclRefs(const ir::Node& n, std::set<std::string>& out) {
  if (n.kind == K::DeclRef && !n.name.empty())
    out.insert(n.name);
  for (const ir::Node* k : n.kids) {
    if (k)
      collectDeclRefs(*k, out);
  }
}

/// Control never falls through the end of this statement.
bool leaves(const ir::Node& n) {
  if (n.kind == K::Return || n.kind == K::Break || n.kind == K::Continue || n.kind == K::Goto ||
      n.kind == K::Throw)
    return true;
  return n.kind == K::Compound && !n.kids.empty() && n.kids.back() && leaves(*n.kids.back());
}

IntEnv joinEnv(const IntEnv& a, const IntEnv& b) {
  IntEnv out;
  for (const auto& [name, va] : a) {
    auto it = b.find(name);
    if (va && it != b.end() && it->second && va->type == it->second->type)
      out[name] = TypedRange{va->type, joinRange(va->range, it->second->range)};
    else
      out[name] = std::nullopt;
  }
  for (const auto& [name, vb] : b) {
    if (!out.count(name))
      out[name] = std::nullopt;
  }
  return out;
}

bool isReference(const ir::Type* t) {
  return t && t->canonicalKind == ir::Type::Kind::Pointer && !t->isPointer;
}

/// Store a value into a variable of the given IR type.
std::optional<TypedRange> storeAs(const std::optional<TypedRange>& v, const ir::Type* type) {
  const auto t = intTypeOf(type);
  if (!v || !t)
    return std::nullopt;
  return convertRange(*v, *t);
}

/// Apply what `cond == truth` says about variables being zero. Returns false
/// when the known values contradict it (the branch cannot be taken).
bool refineZero(const ir::Node* cond, bool truth, IntEnv& env) {
  const ir::Node* u = unwrapExpr(cond);
  if (!u)
    return true;
  if (u->kind == K::Unary && u->opSpelling == "!" && !u->kids.empty())
    return refineZero(u->kids[0], !truth, env);
  if (u->kind == K::Binary && u->kids.size() >= 2) {
    if (u->opSpelling == (truth ? "&&" : "||")) {
      const bool left = refineZero(u->kids[0], truth, env);
      return refineZero(u->kids[1], truth, env) && left;
    }
    if (u->opSpelling == "!=" || u->opSpelling == "==") {
      const bool nonZero = (u->opSpelling == "!=") == truth;
      for (int i = 0; i < 2; ++i) {
        const auto other = evalInt(*u->kids[1 - i], env).value;
        if (other && other->range.lo == 0 && other->range.hi == 0 &&
            !variableOf(u->kids[i]).empty())
          return refineZero(u->kids[i], nonZero, env);
      }
    }
    return true;
  }
  auto it = env.find(variableOf(u));
  if (it == env.end() || !it->second)
    return true;
  IntRange& range = it->second->range;
  if (!truth) {
    const bool feasible = range.contains(0);
    range = rangeOf(0);
    return feasible;
  }
  if (range.lo == 0 && range.hi == 0) {
    it->second = std::nullopt;
    return false;
  }
  if (range.lo == 0)
    range.lo = 1;
  else if (range.hi == 0)
    range.hi = -1;
  return true;
}

class Walker {
 public:
  explicit Walker(const IntWalkHooks& hooks) : hooks_(hooks) {}

  void walk(const ir::Node& n) {
    switch (n.kind) {
    case K::ParmVar:
      if (!n.name.empty()) {
        locals_.insert(n.name);
        state_.env[n.name] = std::nullopt;
        if (isReference(n.type))
          references_.insert(n.name);
      }
      return;
    case K::Var:
      var(n);
      return;
    case K::If:
    case K::Conditional:
      branch(n);
      return;
    case K::While:
    case K::DoWhile:
    case K::For:
    case K::ForRange:
    case K::Switch:
      loop(n);
      return;
    case K::Try:
      tryStmt(n);
      return;
    case K::Lambda:
      // The body is a function of its own; it may write its captures.
      kids(n);
      for (const ir::Node* r : n.refCaptures)
        escape(r->name);
      return;
    case K::Case:
    case K::Default:
      forget(switched_);
      break;
    case K::Label:
      for (auto& [name, v] : state_.env)
        v = std::nullopt;
      break;
    case K::Binary:
    case K::Unary:
      op(n);
      return;
    case K::Return:
      if (!n.kids.empty() && n.kids.front() && hooks_.onAssign)
        hooks_.onAssign("return", n.kids.front()->loc);
      break;
    default:
      break;
    }
    kids(n);
    if (n.kind == K::Cast)
      notify(n);
    if (n.kind == K::Call) {
      escapeReferenceArgs(n);
      forgetShared();
    }
  }

 private:
  void kids(const ir::Node& n) {
    for (const ir::Node* k : n.kids) {
      if (k)
        walk(*k);
    }
  }

  void notify(const ir::Node& n) {
    if (hooks_.onOperator)
      hooks_.onOperator(n, state_);
  }

  void forget(const std::set<std::string>& names) {
    for (const std::string& name : names)
      state_.env[name] = std::nullopt;
  }

  /// Forget everything that code outside this function's view may write.
  void forgetShared() {
    for (auto& [name, v] : state_.env) {
      if (!locals_.count(name))
        v = std::nullopt;
    }
  }

  /// The variable is reachable through a pointer or reference from now on.
  void escape(const std::string& name) {
    if (name.empty())
      return;
    locals_.erase(name);
    state_.env[name] = std::nullopt;
  }

  void escapeReferenceArgs(const ir::Node& call) {
    const ir::Node* callee = call.kids.empty() ? nullptr : unwrapExpr(call.kids[0]);
    const ir::Type* t = callee ? callee->type : nullptr;
    for (int hop = 0; t && t->kind != ir::Type::Kind::Function && hop < 8; ++hop)
      t = t->pointee ? t->pointee : t->base;
    if (!t || t->kind != ir::Type::Kind::Function)
      return;
    for (size_t i = 0; i < t->paramTypes.size() && i + 1 < call.kids.size(); ++i) {
      if (isReference(t->paramTypes[i]))
        escape(variableOf(call.kids[i + 1]));
    }
  }

  /// A handler starts from any point of the body.
  void tryStmt(const ir::Node& n) {
    const IntEnv before = state_.env;
    std::set<std::string> modified;
    IntEnv joined;
    bool reached = false;
    for (size_t i = 0; i < n.kids.size(); ++i) {
      if (!n.kids[i])
        continue;
      if (i > 0) {
        state_.env = before;
        forget(modified);
        forgetShared();
      } else {
        collectModified(*n.kids[i], modified);
      }
      walk(*n.kids[i]);
      const ir::Node& block =
          n.kids[i]->kind == K::Catch && !n.kids[i]->kids.empty() && n.kids[i]->kids.back()
              ? *n.kids[i]->kids.back()
              : *n.kids[i];
      if (leaves(block))
        continue;
      joined = reached ? joinEnv(joined, state_.env) : state_.env;
      reached = true;
    }
    if (reached)
      state_.env = joined;
  }

  void var(const ir::Node& n) {
    if (!n.name.empty())
      locals_.insert(n.name);
    const ir::Node* init = n.kids.empty() ? nullptr : n.kids.front();
    if (n.name.empty() || !init) {
      kids(n);
      if (!n.name.empty())
        state_.env[n.name] = std::nullopt;
      return;
    }
    state_.target = n.name;
    walk(*init);
    state_.env[n.name] = storeAs(evalInt(*init, state_.env).value, n.type);
    if (hooks_.onAssign)
      hooks_.onAssign(n.name, init->loc);
    state_.target.clear();
    if (isReference(n.type)) { // an alias: neither name can be tracked
      escape(variableOf(init));
      escape(n.name);
      references_.insert(n.name);
    }
  }

  /// If (stringValue "i": init statement first) and Conditional.
  void branch(const ir::Node& n) {
    const size_t c = n.kind == K::If && n.stringValue == "i" ? 1 : 0;
    if (n.kids.size() < c + 2 || !n.kids[c] || !n.kids[c + 1]) {
      kids(n);
      return;
    }
    if (c && n.kids[0])
      walk(*n.kids[0]);
    walk(*n.kids[c]);
    const auto savedGuards = state_.guarded;
    collectDeclRefs(*n.kids[c], state_.guarded);
    const IntEnv before = state_.env;

    bool thenLeaves = !refineZero(n.kids[c], true, state_.env);
    walk(*n.kids[c + 1]);
    const IntEnv afterThen = state_.env;
    thenLeaves = thenLeaves || leaves(*n.kids[c + 1]);

    state_.env = before;
    bool elseLeaves = !refineZero(n.kids[c], false, state_.env);
    if (n.kids.size() > c + 2 && n.kids[c + 2]) {
      walk(*n.kids[c + 2]);
      elseLeaves = elseLeaves || leaves(*n.kids[c + 2]);
    }
    if (elseLeaves && !thenLeaves)
      state_.env = afterThen;
    else if (!thenLeaves)
      state_.env = joinEnv(afterThen, state_.env);
    state_.guarded = savedGuards;
  }

  void loop(const ir::Node& n) {
    std::set<std::string> modified;
    collectModified(n, modified);
    forget(modified);
    const auto savedSwitched = switched_;
    if (n.kind == K::Switch)
      switched_ = modified;
    kids(n);
    switched_ = savedSwitched;
    forget(modified);
  }

  void op(const ir::Node& n) {
    const bool assign = n.kind == K::Binary && isAssignOpSpelling(n.opSpelling);
    const std::string name =
        (assign || isIncDec(n)) && !n.kids.empty() ? variableOf(n.kids[0]) : "";
    if (assign && !name.empty() && n.kids.size() >= 2 && n.kids[1]) {
      const std::string outer = state_.target;
      state_.target = name;
      walk(*n.kids[1]);
      const ir::Node& lhs = *unwrapExpr(n.kids[0]);
      notify(n);
      state_.env[name] = storeAs(evalInt(n, state_.env).value, lhs.type);
      if (hooks_.onAssign)
        hooks_.onAssign(name, n.kids[1]->loc);
      state_.target = outer;
      if (references_.count(name)) {
        state_.env[name] = std::nullopt;
        forgetShared();
      }
      return;
    }
    kids(n);
    notify(n);
    if (assign || (isIncDec(n) && name.empty()))
      forgetShared(); // a store through a pointer or into an object
    if (n.kind == K::Unary && !n.kids.empty()) {
      if (isIncDec(n) && references_.count(name))
        forgetShared();
      else if (isIncDec(n) && !name.empty())
        state_.env[name] = storeAs(evalInt(n, state_.env).value, unwrapExpr(n.kids[0])->type);
      else if (n.opSpelling == "&" && !variableOf(n.kids[0]).empty())
        escape(variableOf(n.kids[0]));
    }
  }

  const IntWalkHooks& hooks_;
  IntWalkState state_;
  std::set<std::string> locals_;     ///< not reachable from other code
  std::set<std::string> references_; ///< never tracked
  std::set<std::string> switched_;   ///< modified by the enclosing switch
};

} // namespace

const ir::Node* unwrapExpr(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1 &&
         n->kids.front())
    n = n->kids.front();
  return n;
}

bool isAssignOpSpelling(const std::string& op) {
  return op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
         op == "&=" || op == "|=" || op == "^=" || op == "<<=" || op == ">>=";
}

RangeResult evalInt(const ir::Node& expr, const IntEnv& env) {
  const ir::Node& u = *unwrapExpr(&expr);
  RangeResult unknown;
  switch (u.kind) {
  case K::IntegerLiteral: {
    const auto v = literalValue(u);
    if (!v)
      return unknown;
    const IntType t = intTypeOf(u).value_or(IntType{*v > INT32_MAX ? 64u : 32u, true, false});
    if (!t.isSigned && t.width >= 64 && *v < 0)
      return unknown; // above LLONG_MAX
    unknown.value = TypedRange{t, rangeOf(*v)};
    return unknown;
  }
  case K::DeclRef: {
    auto it = env.find(u.name);
    if (it != env.end())
      unknown.value = it->second;
    return unknown;
  }
  case K::Cast: {
    if (u.kids.empty() || !u.kids.back())
      return unknown;
    const auto t = intTypeOf(u);
    const auto v = evalInt(*u.kids.back(), env).value;
    if (t && v)
      unknown.value = convertRange(*v, *t);
    return unknown;
  }
  case K::Unary: {
    if (u.kids.empty() || !u.kids.front())
      return unknown;
    const auto a = evalInt(*u.kids.front(), env).value;
    if (u.opSpelling == "++" || u.opSpelling == "--") {
      // Computed in the promoted type; the value of the expression itself is
      // left unknown (prefix and postfix are not told apart).
      const RangeResult r = binaryRange(u.opSpelling.substr(0, 1), a,
                                        TypedRange{IntType{32, true, false}, rangeOf(1)});
      return r;
    }
    return unaryRange(u.opSpelling, a);
  }
  case K::Binary: {
    if (u.kids.size() < 2 || !u.kids[0] || !u.kids[1])
      return unknown;
    if (u.opSpelling == "=" || u.opSpelling == ",") {
      unknown.value = evalInt(*u.kids[1], env).value;
      return unknown;
    }
    std::string op = u.opSpelling;
    if (isAssignOpSpelling(op))
      op.pop_back();
    return binaryRange(op, evalInt(*u.kids[0], env).value, evalInt(*u.kids[1], env).value);
  }
  default:
    return unknown;
  }
}

void walkIntRanges(const ir::Node& fn, const IntWalkHooks& hooks) { Walker(hooks).walk(fn); }

} // namespace kagami::midend
