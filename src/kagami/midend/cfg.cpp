#include "midend/cfg.h"

#include "ir/ir_dump.h" // walkPreorder, collectFunctions
#include "midend/reach.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace kagami::midend {
namespace {

/// Block where control continues; empty when the statement never falls through.
using Flow = std::optional<unsigned>;

/// One entry per enclosing loop or switch, innermost last.
struct Scope {
  bool isSwitch = false;
  unsigned head = 0; ///< switch dispatch block
  bool hasDefault = false;
  /// Jump sources; linked once the target block has been created.
  std::vector<std::pair<unsigned, ir::SourceLocation>> breaks;
  std::vector<std::pair<unsigned, ir::SourceLocation>> continues;
};

/// Blocks whose exceptional exit reaches the handlers of one enclosing try.
struct TryFrame {
  std::vector<unsigned> sources;
};

struct PendingGoto {
  unsigned block = 0;
  std::string label;
  ir::SourceLocation loc;
};

ir::Node* kidAt(const ir::Node* n, size_t i) { return i < n->kids.size() ? n->kids[i] : nullptr; }

std::string condText(ir::Node* n) {
  if (!n)
    return {};
  std::string s;
  if (!n->opSpelling.empty()) {
    s = n->opSpelling;
  } else if (!n->name.empty()) {
    s = n->name;
  } else {
    s = n->kindName();
  }
  if (n->loc.valid())
    s += " @" + std::to_string(n->loc.line);
  return s;
}

ir::SourceLocation locOf(const ir::Node* n) { return n ? n->loc : ir::SourceLocation{}; }

/// Strip the wrappers libclang puts around an expression (implicit casts, parens).
const ir::Node* unwrap(const ir::Node* n) {
  using K = ir::Node::Kind;
  while (n && n->kids.size() == 1 &&
         (n->kind == K::Unexposed || n->kind == K::ParenExpr || n->kind == K::Cast ||
          n->kind == K::ExprStmt))
    n = n->kids.front();
  return n;
}

/// Something in `n` that runs may raise an exception. Lambda bodies and
/// unevaluated operands do not run here.
bool mayThrow(const ir::Node* n) {
  using K = ir::Node::Kind;
  if (!n)
    return false;
  if (n->kind == K::Call || n->kind == K::Throw || n->kind == K::New || n->kind == K::Construct)
    return true;
  return std::any_of(n->kids.begin(), n->kids.end(), mayThrow);
}

/// Truth value of a condition that is a literal; empty for anything else.
std::optional<bool> literalCondition(const ir::Node* n) {
  using K = ir::Node::Kind;
  while (n && n->kids.size() == 1 && (n->kind == K::Unexposed || n->kind == K::ParenExpr))
    n = n->kids.front();
  if (!n)
    return std::nullopt;
  if ((n->kind == K::IntegerLiteral || n->kind == K::BoolLiteral ||
       n->kind == K::CharacterLiteral) &&
      n->intValue)
    return *n->intValue != 0;
  return std::nullopt;
}

/// A statement that is a direct call to a function that never returns.
bool isNoReturnCall(const ir::Node* s) {
  const ir::Node* call = unwrap(s);
  if (!call || call->kind != ir::Node::Kind::Call || call->kids.empty())
    return false;
  const ir::Node* callee = unwrap(call->kids.front());
  if (!callee)
    return false;
  if (callee->isNoReturn)
    return true;
  if (callee->kind != ir::Node::Kind::DeclRef)
    return false;
  static const char* const kNames[] = {"exit", "abort", "_Exit", "_exit", "longjmp", "quick_exit"};
  return std::find(std::begin(kNames), std::end(kNames), callee->name) != std::end(kNames);
}

/// True when a DeclStmt declares only variables without an initializer, i.e.
/// no code runs for it.
bool isPlainDecl(const ir::Node* s) {
  return std::all_of(s->kids.begin(), s->kids.end(),
                     [](const ir::Node* k) { return !k || k->kids.empty(); });
}

// Every build function takes the block control arrives in (empty: the code is
// not reachable by fallthrough) and returns the block control leaves from.
class Builder {
 public:
  explicit Builder(ir::Node* fn) { cfg_.function = fn; }

  std::unique_ptr<Cfg> run() {
    ir::Node* body = nullptr;
    for (ir::Node* k : cfg_.function->kids) {
      if (k->kind == ir::Node::Kind::Compound) {
        body = k;
        break;
      }
    }
    unsigned entry = newBlock("entry");
    if (!body) {
      cfg_.notes.push_back("no body (declaration only)");
      B(entry).closed = true;
    } else {
      cfg_.fallthroughExit = build(body, entry);
    }
    resolvePendingGotos();
    return std::make_unique<Cfg>(std::move(cfg_));
  }

 private:
  Cfg cfg_;
  std::vector<Scope> scopes_;
  std::unordered_map<std::string, unsigned> labelToBlock_;
  std::vector<PendingGoto> pending_;
  std::vector<TryFrame> tries_; ///< enclosing try bodies, innermost last

  // --- block management ----------------------------------------------------

  unsigned newBlock(std::string label) {
    CfgBlock b;
    b.id = static_cast<unsigned>(cfg_.blocks.size());
    b.label = std::move(label);
    cfg_.blocks.push_back(std::move(b));
    return b.id;
  }

  CfgBlock& B(unsigned i) { return cfg_.blocks[i]; }

  /// The current block, or a fresh one without predecessors for dead code.
  unsigned open(Flow cur) { return cur ? *cur : newBlock("cont"); }

  void addStmt(unsigned b, ir::Node* s) {
    CfgBlock& blk = B(b);
    if (!blk.startLoc.valid() && s->loc.valid())
      blk.startLoc = s->loc;
    blk.stmts.push_back(s);
  }

  void edge(unsigned from, unsigned to, std::string cond, const ir::SourceLocation& loc,
            EdgeKind kind = EdgeKind::Plain) {
    B(from).succs.push_back({to, std::move(cond), loc, kind});
    B(from).closed = true;
  }

  void setCondition(unsigned block, ir::Node* cond, ir::Node* branch) {
    B(block).cond = cond;
    B(block).branch = branch;
  }

  void link(Flow from, unsigned to, const char* cond = "", const ir::SourceLocation& loc = {}) {
    if (from)
      edge(*from, to, cond, loc);
  }

  /// `block` may leave by exception while evaluating `expr`.
  void raise(unsigned block, const ir::Node* expr) {
    if (!tries_.empty() && mayThrow(expr))
      tries_.back().sources.push_back(block);
  }

  /// Append `s` to the current block. Inside a try, a statement that may throw
  /// gets a new block, so the handlers see the state from before it.
  unsigned emit(Flow cur, ir::Node* s) {
    unsigned b = open(cur);
    if (cur && !tries_.empty() && mayThrow(s)) {
      const unsigned next = newBlock("try.stmt");
      edge(b, next, "", s->loc);
      tries_.back().sources.push_back(b);
      b = next;
    }
    addStmt(b, s);
    return b;
  }

  // --- statement dispatch ----------------------------------------------------

  Flow build(ir::Node* s, Flow cur) {
    using K = ir::Node::Kind;
    if (!s)
      return cur;
    switch (s->kind) {
    case K::Compound:
      for (ir::Node* k : s->kids)
        cur = build(k, cur);
      return cur;
    case K::DeclStmt:
    case K::NullStmt: {
      // Nothing runs here, so it is not dead code either.
      if (!cur && (s->kind == K::NullStmt || isPlainDecl(s)))
        return cur;
      return emit(cur, s);
    }
    case K::Return: {
      const unsigned b = emit(cur, s);
      B(b).closed = true;
      return std::nullopt;
    }
    case K::Break:
    case K::Continue:
      return buildJump(s, cur);
    case K::Goto: {
      const unsigned b = open(cur);
      addStmt(b, s);
      B(b).closed = true;
      pending_.push_back({b, s->name, s->loc});
      return std::nullopt;
    }
    case K::Label: {
      // A label always starts a new block (goto landing site).
      const unsigned lb = newBlock("label:" + s->name);
      link(cur, lb, "fallthrough", s->loc);
      labelToBlock_[s->name] = lb;
      B(lb).startLoc = s->loc;
      return build(kidAt(s, 0), lb);
    }
    case K::Case:
    case K::Default:
      return buildCase(s, cur);
    case K::If:
      return buildIf(s, cur);
    case K::While:
      return buildWhile(s, cur);
    case K::DoWhile:
      return buildDo(s, cur);
    case K::For:
      return buildFor(s, cur);
    case K::Switch:
      return buildSwitch(s, cur);
    case K::ForRange:
      return buildForRange(s, cur);
    case K::Try:
      return buildTry(s, cur);
    default: {
      const ir::Node* expr = unwrap(s);
      if (expr && expr->kind == K::Throw) {
        // Leaves only by exception: to the handlers, or out of the function.
        const unsigned b = open(cur);
        addStmt(b, s);
        B(b).closed = true;
        raise(b, s);
        return std::nullopt;
      }
      // Expression statements and opaque statements: emit as-is.
      const unsigned b = emit(cur, s);
      if (isNoReturnCall(s)) {
        B(b).closed = true;
        return std::nullopt;
      }
      return b;
    }
    }
  }

  Flow buildJump(ir::Node* s, Flow cur) {
    const bool isBreak = s->kind == ir::Node::Kind::Break;
    const unsigned b = open(cur);
    addStmt(b, s);
    for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
      if (!isBreak && it->isSwitch)
        continue;
      (isBreak ? it->breaks : it->continues).push_back({b, s->loc});
      B(b).closed = true;
      return std::nullopt;
    }
    cfg_.notes.push_back(
        std::string(isBreak ? "break outside loop/switch" : "continue outside loop") + " (line " +
        std::to_string(s->loc.line) + ")");
    return b;
  }

  // --- structured constructs --------------------------------------------------

  /// Leading kids of if/switch/while that run before the condition: a C++17
  /// init statement and/or the condition variable.
  Flow buildPrelude(ir::Node* s, size_t count, Flow cur) {
    for (size_t i = 0; i < count; ++i) {
      ir::Node* k = s->kids[i];
      if (!k)
        continue;
      cur = emit(cur, k);
    }
    return cur;
  }

  Flow buildIf(ir::Node* s, Flow cur) {
    // [init?, condvar?, cond, then, else?]; the frontend marks an init
    // statement with "i" when the kid kinds alone cannot tell.
    size_t skip = s->stringValue == "i" ? 1 : 0;
    while (skip < s->kids.size() && s->kids[skip] &&
           (s->kids[skip]->kind == ir::Node::Kind::DeclStmt ||
            s->kids[skip]->kind == ir::Node::Kind::Var))
      ++skip;
    ir::Node* cond = kidAt(s, skip);
    ir::Node* thn = kidAt(s, skip + 1);
    ir::Node* els = kidAt(s, skip + 2);

    const unsigned head = open(buildPrelude(s, std::min(skip, s->kids.size()), cur));
    const ir::SourceLocation condLoc = locOf(cond);
    raise(head, cond);

    setCondition(head, cond, s);
    const unsigned t = newBlock("then");
    edge(head, t, condText(cond), condLoc, EdgeKind::True);
    const Flow thenEnd = build(thn, t);

    Flow elseEnd;
    if (els) {
      const unsigned e = newBlock("else");
      edge(head, e, "else", condLoc, EdgeKind::False);
      elseEnd = build(els, e);
    }

    const unsigned after = newBlock("after-if");
    if (!els)
      edge(head, after, "else", condLoc, EdgeKind::False); // false → after-if
    link(thenEnd, after, "", locOf(thn));
    link(elseEnd, after, "", locOf(els));
    return after;
  }

  /// Link the break statements of the innermost scope to `after` and pop it.
  void closeScope(unsigned after) {
    for (const auto& [from, loc] : scopes_.back().breaks)
      edge(from, after, "break", loc);
    scopes_.pop_back();
  }

  void linkContinues(unsigned target) {
    for (const auto& [from, loc] : scopes_.back().continues)
      edge(from, target, "continue", loc);
  }

  Flow buildWhile(ir::Node* s, Flow cur) {
    // [condvar?, cond, body]
    const size_t n = s->kids.size();
    ir::Node* cond = n >= 2 ? s->kids[n - 2] : nullptr;
    ir::Node* body = n >= 1 ? s->kids[n - 1] : nullptr;
    const ir::SourceLocation condLoc = locOf(cond);

    const unsigned pre = open(cur);
    const unsigned h = newBlock("while.cond");
    edge(pre, h, condText(cond), condLoc);
    const unsigned test = open(buildPrelude(s, n >= 2 ? n - 2 : 0, h));
    raise(test, cond);

    setCondition(test, cond, s);
    const unsigned bodyB = newBlock("while.body");
    edge(test, bodyB, condText(cond), condLoc, EdgeKind::True);
    scopes_.push_back({});
    link(build(body, bodyB), h, "", locOf(body)); // back edge to cond
    linkContinues(h);

    const unsigned after = newBlock("after-while");
    if (literalCondition(cond) != true)
      edge(test, after, "exit", condLoc, EdgeKind::False);
    closeScope(after);
    return after;
  }

  Flow buildDo(ir::Node* s, Flow cur) {
    ir::Node* body = kidAt(s, 0);
    ir::Node* cond = kidAt(s, 1);
    const ir::SourceLocation condLoc = locOf(cond);

    const unsigned pre = open(cur);
    const unsigned bodyB = newBlock("do.body");
    edge(pre, bodyB, "", s->loc);
    scopes_.push_back({});
    const Flow end = build(body, bodyB);

    const unsigned h = newBlock("do.cond");
    link(end, h, "", locOf(body));
    linkContinues(h);
    raise(h, cond);
    const std::optional<bool> constant = literalCondition(cond);
    setCondition(h, cond, s);
    if (constant != false)
      edge(h, bodyB, condText(cond), condLoc, EdgeKind::True);

    const unsigned after = newBlock("after-do");
    if (constant != true)
      edge(h, after, "exit", condLoc, EdgeKind::False);
    closeScope(after);
    return after;
  }

  Flow buildFor(ir::Node* s, Flow cur) {
    // Kids are the parts that are present, in source order, then the body.
    // With one or two parts the frontend records which ones ("i", "c", "n").
    const size_t parts = s->kids.empty() ? 0 : s->kids.size() - 1;
    ir::Node* body = s->kids.empty() ? nullptr : s->kids.back();
    std::string roles = s->stringValue;
    if (roles.size() != parts) {
      // All three present, or unknown (header produced by a macro).
      static const char* const kGuess[] = {"", "c", "cn", "icn"};
      roles = kGuess[std::min<size_t>(parts, 3)];
      // A header that starts by assigning starts with its initialisation:
      // `for (i = 0; i < n;)` must not run while `i = 0` holds. A second part
      // that counts up is the step; `i--` is how a loop counts down.
      const auto starts = [](const ir::Node* n) {
        const ir::Node* e = unwrap(n);
        return n && (n->kind == ir::Node::Kind::DeclStmt ||
                     (e && e->kind == ir::Node::Kind::Binary && e->opSpelling == "="));
      };
      const auto steps = [](const ir::Node* n) {
        const ir::Node* e = unwrap(n);
        return e && (e->opSpelling == "++" || e->opSpelling == "+=");
      };
      if (parts > 0 && parts < 3 && starts(s->kids[0]))
        roles = parts == 1 ? "i" : steps(s->kids[1]) ? "in" : "ic";
    }
    ir::Node* init = nullptr;
    ir::Node* cond = nullptr;
    ir::Node* inc = nullptr;
    for (size_t i = 0; i < roles.size() && i < parts; ++i)
      (roles[i] == 'i' ? init : roles[i] == 'c' ? cond : inc) = s->kids[i];

    const unsigned pre = init ? emit(cur, init) : open(cur);
    const ir::SourceLocation condLoc = locOf(cond);
    const unsigned h = newBlock("for.cond");
    edge(pre, h, condText(cond), condLoc);
    raise(h, cond);

    setCondition(h, cond, s);
    const unsigned bodyB = newBlock("for.body");
    edge(h, bodyB, condText(cond), condLoc, cond ? EdgeKind::True : EdgeKind::Plain);
    scopes_.push_back({});
    const Flow end = build(body, bodyB);

    unsigned incB = newBlock("for.inc");
    link(end, incB, "", locOf(body));
    linkContinues(incB);
    if (inc)
      incB = emit(incB, inc);
    edge(incB, h, "increment", locOf(inc));

    const unsigned after = newBlock("after-for");
    if (cond && literalCondition(cond) != true)
      edge(h, after, "exit", condLoc, EdgeKind::False); // else only break leaves
    closeScope(after);
    return after;
  }

  Flow buildSwitch(ir::Node* s, Flow cur) {
    // [init?, condvar?, cond, body]
    const size_t n = s->kids.size();
    ir::Node* cond = n >= 2 ? s->kids[n - 2] : nullptr;
    ir::Node* body = n >= 1 ? s->kids[n - 1] : nullptr;
    const ir::SourceLocation condLoc = locOf(cond);

    const unsigned pre = open(buildPrelude(s, n >= 2 ? n - 2 : 0, cur));
    const unsigned d = newBlock("switch");
    edge(pre, d, condText(cond), condLoc);
    raise(d, cond);
    setCondition(d, cond, s);

    Scope scope;
    scope.isSwitch = true;
    scope.head = d;
    scopes_.push_back(std::move(scope));
    // Control enters the body only through a case label.
    const Flow end = build(body, std::nullopt);
    const bool hasDefault = scopes_.back().hasDefault;

    const unsigned after = newBlock("after-switch");
    if (!hasDefault)
      edge(d, after, "no case", condLoc, EdgeKind::Default);
    link(end, after, "fallthrough");
    closeScope(after);
    return after;
  }

  Flow buildForRange(ir::Node* s, Flow cur) {
    // [loop variable..., range expression, body]
    const size_t n = s->kids.size();
    ir::Node* range = n >= 2 ? s->kids[n - 2] : nullptr;
    ir::Node* body = n >= 1 ? s->kids[n - 1] : nullptr;

    const unsigned pre = range ? emit(cur, range) : open(cur);
    const unsigned h = newBlock("range.cond");
    edge(pre, h, "", locOf(range));
    setCondition(h, nullptr, s);

    unsigned bodyB = newBlock("range.body");
    edge(h, bodyB, "range", {});
    for (size_t i = 0; i + 2 < n; ++i)
      bodyB = emit(bodyB, s->kids[i]); // the variable, once per iteration
    scopes_.push_back({});
    link(build(body, bodyB), h, "", locOf(body));
    linkContinues(h);

    const unsigned after = newBlock("after-range");
    edge(h, after, "exit", {}); // includes zero iterations
    closeScope(after);
    return after;
  }

  Flow buildTry(ir::Node* s, Flow cur) {
    // [Compound body, Catch...]; Catch: [Var?, Compound] (no Var: catch(...))
    const unsigned pre = open(cur);
    const unsigned bodyB = newBlock("try.body");
    edge(pre, bodyB, "", s->loc);
    tries_.push_back({});
    const Flow end = build(kidAt(s, 0), bodyB);
    std::vector<unsigned> sources = std::move(tries_.back().sources);
    tries_.pop_back();
    if (sources.empty())
      sources.push_back(pre); // nothing visibly throws; do not call handlers dead

    // Handlers are built outside this try: what they throw goes further out.
    std::vector<unsigned> handlers;
    std::vector<Flow> ends;
    bool catchAll = false;
    for (size_t i = 1; i < s->kids.size(); ++i) {
      ir::Node* c = s->kids[i];
      const unsigned h = newBlock("catch");
      B(h).startLoc = c->loc;
      handlers.push_back(h);
      catchAll = catchAll || c->kids.size() < 2;
      Flow flow = h;
      for (ir::Node* k : c->kids)
        flow = build(k, flow);
      ends.push_back(flow);
    }

    const unsigned after = newBlock("after-try");
    link(end, after, "", s->loc);
    for (const Flow& e : ends)
      link(e, after, "", s->loc);

    for (unsigned from : sources) {
      for (unsigned h : handlers)
        B(from).succs.push_back({h, "exception", {}, EdgeKind::Exception});
    }
    if (!catchAll && !tries_.empty()) {
      auto& outer = tries_.back().sources;
      outer.insert(outer.end(), sources.begin(), sources.end());
    }
    return after;
  }

  /// case/default label, at any depth inside its switch.
  Flow buildCase(ir::Node* s, Flow cur) {
    const bool isDefault = s->kind == ir::Node::Kind::Default;
    // [value, (range end,) sub-statement] / [sub-statement]
    ir::Node* sub = nullptr;
    if (s->kids.size() >= (isDefault ? 1u : 2u))
      sub = s->kids.back();

    const auto sw =
        std::find_if(scopes_.rbegin(), scopes_.rend(), [](const Scope& x) { return x.isSwitch; });
    if (sw == scopes_.rend()) {
      cfg_.notes.push_back("case outside switch (line " + std::to_string(s->loc.line) + ")");
      return build(sub, cur);
    }
    const unsigned cb = newBlock(isDefault ? "default" : "case");
    B(cb).startLoc = s->loc;
    std::string label = "default";
    if (!isDefault)
      label = "case " + (s->intValue ? std::to_string(*s->intValue) : "?");
    sw->hasDefault = sw->hasDefault || isDefault;
    // Not edge(): the dispatch block is closed already.
    B(sw->head).succs.push_back(
        {cb, std::move(label), s->loc, isDefault ? EdgeKind::Default : EdgeKind::Case, s});
    link(cur, cb, "fallthrough");
    return build(sub, cb);
  }

  void resolvePendingGotos() {
    for (const PendingGoto& p : pending_) {
      auto it = labelToBlock_.find(p.label);
      if (it != labelToBlock_.end()) {
        edge(p.block, it->second, "goto " + p.label, p.loc);
      } else {
        cfg_.notes.push_back("unresolved goto label '" + p.label + "'");
      }
    }
  }
};

} // namespace

std::unique_ptr<Cfg> buildCfg(ir::Node* functionDecl) {
  if (!functionDecl)
    return nullptr;
  Builder b(functionDecl);
  return b.run();
}

namespace {

/// Every way of running `n` ends in a call that does not return, also inside a
/// statement expression: `(x, ({ if (0) ; else abort(); }))`.
bool alwaysStops(const ir::Node* n) {
  using K = ir::Node::Kind;
  n = unwrap(n);
  if (!n)
    return false;
  if (n->kind == K::Call)
    return isNoReturnCall(n);
  if (n->kind == K::Binary && n->opSpelling == "," && n->kids.size() == 2)
    return alwaysStops(n->kids[0]) || alwaysStops(n->kids[1]);
  if (n->kind == K::Unary && n->opSpelling == "__extension__" && n->kids.size() == 1)
    return alwaysStops(n->kids.front());
  if (n->kind == K::Compound) // no `return` in the function: nothing leaves early
    return std::any_of(n->kids.begin(), n->kids.end(), alwaysStops);
  if (n->kind == K::If && n->kids.size() == 3) {
    if (const std::optional<bool> constant = literalCondition(n->kids[0]))
      return alwaysStops(n->kids[*constant ? 1 : 2]);
    return alwaysStops(n->kids[1]) && alwaysStops(n->kids[2]);
  }
  return false;
}

/// A function without a `return` whose end lies behind an `assert(0)` spelled as
/// above. The graph of its body is left alone: code after an assertion inside a
/// function that does return is no dead code worth a report.
bool endsInAssertion(const Cfg& cfg) {
  if (!cfg.fallthroughExit)
    return false;
  std::vector<bool> stops(cfg.blocks.size(), false), seen(cfg.blocks.size(), false);
  for (const CfgBlock& b : cfg.blocks) {
    for (ir::Node* s : b.stmts) {
      for (const ir::Node* n : ir::walkPreorder(s)) {
        if (n->kind == ir::Node::Kind::Return)
          return false;
      }
      stops[b.id] = stops[b.id] || alwaysStops(s);
    }
  }
  std::vector<unsigned> todo{0};
  seen[0] = true;
  while (!todo.empty()) {
    const unsigned b = todo.back();
    todo.pop_back();
    if (stops[b])
      continue;
    if (b == *cfg.fallthroughExit)
      return false;
    for (const CfgEdge& e : cfg.blocks[b].succs) {
      if (!seen[e.target]) {
        seen[e.target] = true;
        todo.push_back(e.target);
      }
    }
  }
  return true;
}

/// Some path leaves the function normally.
bool canReturn(const Cfg& cfg) {
  const ReachResult reach = buildReachability(cfg);
  if (cfg.fallthroughExit && reach.reachable[*cfg.fallthroughExit])
    return !endsInAssertion(cfg);
  for (const CfgBlock& b : cfg.blocks) {
    if (!reach.reachable[b.id])
      continue;
    // Also finds a return hidden in an opaque statement.
    for (ir::Node* s : b.stmts) {
      for (const ir::Node* n : ir::walkPreorder(s)) {
        if (n->kind == ir::Node::Kind::Return)
          return true;
      }
    }
  }
  return false;
}

} // namespace

void inferNoReturn(const ir::TranslationUnit& tu) {
  const std::vector<ir::Node*> fns = ir::collectFunctions(tu);
  std::vector<ir::Node*> candidates;
  std::unordered_map<int, std::vector<ir::Node*>> refs; // declId → DeclRefs
  for (ir::Node* fn : fns) {
    const bool hasBody = std::any_of(fn->kids.begin(), fn->kids.end(), [](const ir::Node* k) {
      return k->kind == ir::Node::Kind::Compound;
    });
    if (hasBody && !fn->isNoReturn && !fn->isEntry && fn->declId >= 0)
      candidates.push_back(fn);
    for (ir::Node* n : ir::walkPreorder(fn)) {
      if (n->kind == ir::Node::Kind::DeclRef && n->declId >= 0)
        refs[n->declId].push_back(n);
    }
  }
  // Each round follows one more level of wrappers; the bound is a safety net.
  constexpr int kMaxRounds = 8;
  for (int round = 0; round < kMaxRounds; ++round) {
    bool changed = false;
    for (ir::Node* fn : candidates) {
      if (fn->isNoReturn || refs.find(fn->declId) == refs.end())
        continue; // never called by name: nothing to gain
      const auto cfg = buildCfg(fn);
      if (!cfg->notes.empty() || canReturn(*cfg))
        continue;
      fn->isNoReturn = true;
      for (ir::Node* ref : refs[fn->declId])
        ref->isNoReturn = true;
      changed = true;
    }
    if (!changed)
      break;
  }
}

std::string dumpCfgText(const Cfg& cfg) {
  std::ostringstream out;
  out << "CFG ";
  out << (cfg.function ? cfg.function->name : "?");
  if (cfg.function && cfg.function->loc.valid()) {
    out << "  @" << cfg.function->loc.str();
  }
  out << "\n";
  for (const CfgBlock& b : cfg.blocks) {
    out << "  B" << b.id << " [" << b.label << "]";
    if (b.startLoc.valid())
      out << "  @" << b.startLoc.str();
    out << (b.closed ? " (closed)" : "") << "\n";
    for (ir::Node* s : b.stmts) {
      out << "    #" << s->id << " " << s->kindName();
      if (!s->name.empty())
        out << " " << s->name;
      out << "\n";
    }
    for (const CfgEdge& e : b.succs) {
      out << "    -> B" << e.target;
      if (!e.cond.empty())
        out << "  cond: " << e.cond;
      out << "\n";
    }
  }
  if (!cfg.notes.empty()) {
    out << "  notes:\n";
    for (const std::string& n : cfg.notes)
      out << "    " << n << "\n";
  }
  return out.str();
}

} // namespace kagami::midend