#include "midend/cfg.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <sstream>
#include <unordered_map>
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

/// A statement that is a direct call to a C library function that never returns.
bool isNoReturnCall(const ir::Node* s) {
  const ir::Node* call = unwrap(s);
  if (!call || call->kind != ir::Node::Kind::Call || call->kids.empty())
    return false;
  const ir::Node* callee = unwrap(call->kids.front());
  if (!callee || callee->kind != ir::Node::Kind::DeclRef)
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
      build(body, entry);
    }
    resolvePendingGotos();
    return std::make_unique<Cfg>(std::move(cfg_));
  }

 private:
  Cfg cfg_;
  std::vector<Scope> scopes_;
  std::unordered_map<std::string, unsigned> labelToBlock_;
  std::vector<PendingGoto> pending_;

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

  void edge(unsigned from, unsigned to, std::string cond, const ir::SourceLocation& loc) {
    B(from).succs.push_back({to, std::move(cond), loc});
    B(from).closed = true;
  }

  void link(Flow from, unsigned to, const char* cond = "", const ir::SourceLocation& loc = {}) {
    if (from)
      edge(*from, to, cond, loc);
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
      const unsigned b = open(cur);
      addStmt(b, s);
      return b;
    }
    case K::Return: {
      const unsigned b = open(cur);
      addStmt(b, s);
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
    default: {
      // Expression statements and opaque statements: emit as-is.
      const unsigned b = open(cur);
      addStmt(b, s);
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
      const unsigned b = open(cur);
      addStmt(b, k);
      cur = b;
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

    const unsigned t = newBlock("then");
    edge(head, t, condText(cond), condLoc);
    const Flow thenEnd = build(thn, t);

    Flow elseEnd;
    if (els) {
      const unsigned e = newBlock("else");
      edge(head, e, "else", condLoc);
      elseEnd = build(els, e);
    }

    const unsigned after = newBlock("after-if");
    if (!els)
      edge(head, after, "else", condLoc); // false → after-if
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
    buildPrelude(s, n >= 2 ? n - 2 : 0, h);

    const unsigned bodyB = newBlock("while.body");
    edge(h, bodyB, condText(cond), condLoc);
    scopes_.push_back({});
    link(build(body, bodyB), h, "", locOf(body)); // back edge to cond
    linkContinues(h);

    const unsigned after = newBlock("after-while");
    edge(h, after, "exit", condLoc);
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
    edge(h, bodyB, condText(cond), condLoc);

    const unsigned after = newBlock("after-do");
    edge(h, after, "exit", condLoc);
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
      if (parts > 0 && parts < 3 && s->kids[0] && s->kids[0]->kind == ir::Node::Kind::DeclStmt)
        roles = parts == 1 ? "i" : "ic";
    }
    ir::Node* init = nullptr;
    ir::Node* cond = nullptr;
    ir::Node* inc = nullptr;
    for (size_t i = 0; i < roles.size() && i < parts; ++i)
      (roles[i] == 'i' ? init : roles[i] == 'c' ? cond : inc) = s->kids[i];

    const unsigned pre = open(cur);
    if (init)
      addStmt(pre, init);
    const ir::SourceLocation condLoc = locOf(cond);
    const unsigned h = newBlock("for.cond");
    edge(pre, h, condText(cond), condLoc);

    const unsigned bodyB = newBlock("for.body");
    edge(h, bodyB, condText(cond), condLoc);
    scopes_.push_back({});
    const Flow end = build(body, bodyB);

    const unsigned incB = newBlock("for.inc");
    link(end, incB, "", locOf(body));
    linkContinues(incB);
    if (inc)
      addStmt(incB, inc);
    edge(incB, h, "increment", locOf(inc));

    const unsigned after = newBlock("after-for");
    if (cond)
      edge(h, after, "exit", condLoc); // no condition: only break leaves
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

    Scope scope;
    scope.isSwitch = true;
    scope.head = d;
    scopes_.push_back(std::move(scope));
    // Control enters the body only through a case label.
    const Flow end = build(body, std::nullopt);
    const bool hasDefault = scopes_.back().hasDefault;

    const unsigned after = newBlock("after-switch");
    if (!hasDefault)
      edge(d, after, "no case", condLoc);
    link(end, after, "fallthrough");
    closeScope(after);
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
    B(sw->head).succs.push_back({cb, std::move(label), s->loc});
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