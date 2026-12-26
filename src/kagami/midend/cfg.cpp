#include "midend/cfg.h"

#include <sstream>
#include <unordered_map>

namespace kagami::midend {
namespace {

struct LoopCtx {
  unsigned cont = 0;
  unsigned brk = 0;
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
      buildCompound(body, entry);
    }
    resolvePendingGotos();
    return std::make_unique<Cfg>(std::move(cfg_));
  }

 private:
  Cfg cfg_;
  std::vector<LoopCtx> loops_;
  std::vector<unsigned> switches_;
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

  void addStmt(unsigned b, ir::Node* s) {
    CfgBlock& blk = B(b);
    if (blk.startLoc.valid() == false && s->loc.valid())
      blk.startLoc = s->loc;
    blk.stmts.push_back(s);
  }

  void ensureOpen(unsigned& cur) {
    if (B(cur).closed)
      cur = newBlock("cont");
  }

  unsigned brkTarget(ir::Node* s) {
    if (!switches_.empty())
      return switches_.back();
    if (!loops_.empty())
      return loops_.back().brk;
    cfg_.notes.push_back("break outside loop/switch (line " + std::to_string(s->loc.line) + ")");
    return 0;
  }

  unsigned contTarget(ir::Node* s) {
    if (!loops_.empty())
      return loops_.back().cont;
    cfg_.notes.push_back("continue outside loop (line " + std::to_string(s->loc.line) + ")");
    return 0;
  }

  // --- statement dispatch ----------------------------------------------------

  void buildCompound(ir::Node* compound, unsigned cur) {
    for (ir::Node* s : compound->kids) {
      if (!s)
        continue;
      if (s->kind == ir::Node::Kind::Compound) {
        buildCompound(s, cur);
        continue;
      }
      dispatch(s, cur);
    }
  }

  /// Build a body (compound or single statement) into block `b`; when the
  /// block ends up open and `after` is nonzero, add a fallthrough edge.
  void buildBody(ir::Node* body, unsigned b, unsigned after) {
    if (body) {
      if (body->kind == ir::Node::Kind::Compound) {
        buildCompound(body, b);
      } else {
        unsigned cur = b;
        dispatch(body, cur);
      }
    }
    if (after && !B(b).closed) {
      B(b).succs.push_back({after, "", body ? body->loc : ir::SourceLocation{}});
      B(b).closed = true;
    }
  }

  void dispatch(ir::Node* s, unsigned& cur) {
    using K = ir::Node::Kind;
    switch (s->kind) {
    case K::DeclStmt:
    case K::ExprStmt:
    case K::NullStmt:
      ensureOpen(cur);
      addStmt(cur, s);
      break;
    case K::Return:
      ensureOpen(cur);
      addStmt(cur, s);
      B(cur).closed = true;
      break;
    case K::Break: {
      ensureOpen(cur);
      addStmt(cur, s);
      unsigned t = brkTarget(s);
      if (t) {
        B(cur).succs.push_back({t, "break", s->loc});
        B(cur).closed = true;
      }
      break;
    }
    case K::Continue: {
      ensureOpen(cur);
      addStmt(cur, s);
      unsigned t = contTarget(s);
      if (t) {
        B(cur).succs.push_back({t, "continue", s->loc});
        B(cur).closed = true;
      }
      break;
    }
    case K::Goto: {
      ensureOpen(cur);
      addStmt(cur, s);
      auto it = labelToBlock_.find(s->name);
      if (it != labelToBlock_.end()) {
        B(cur).succs.push_back({it->second, "goto " + s->name, s->loc});
        B(cur).closed = true;
      } else {
        pending_.push_back({cur, s->name, s->loc});
        // A forward goto also terminates its block: statements after
        // it are reachable only via a goto edge landing below, so
        // they must start a fresh block (T-33 dead code).
        B(cur).closed = true;
      }
      break;
    }
    case K::Label: {
      // A label always starts a new block (goto landing site).
      unsigned lb = newBlock("label:" + s->name);
      if (!B(cur).closed) {
        B(cur).succs.push_back({lb, "fallthrough", s->loc});
        B(cur).closed = true;
      }
      labelToBlock_[s->name] = lb;
      addStmt(lb, s);
      cur = lb;
      break;
    }
    case K::If:
      buildIf(s, cur);
      break;
    case K::While:
      buildWhile(s, cur);
      break;
    case K::DoWhile:
      buildDo(s, cur);
      break;
    case K::For:
      buildFor(s, cur);
      break;
    case K::Switch:
      buildSwitch(s, cur);
      break;
    default:
      // Opaque statements (unexposed, etc.): emit as-is.
      ensureOpen(cur);
      addStmt(cur, s);
      break;
    }
  }

  // --- structured constructs --------------------------------------------------

  void buildIf(ir::Node* s, unsigned& cur) {
    ir::Node* cond = kidAt(s, 0);
    ir::Node* thn = kidAt(s, 1);
    ir::Node* els = kidAt(s, 2);

    unsigned t = newBlock("then");
    unsigned e = els ? newBlock("else") : 0;
    unsigned a = newBlock("after-if");

    ensureOpen(cur);
    ir::SourceLocation condLoc = cond ? cond->loc : ir::SourceLocation{};
    B(cur).succs.push_back({t, condText(cond), condLoc});
    if (els)
      B(cur).succs.push_back({e, "else", condLoc});
    else
      B(cur).succs.push_back({a, "else", condLoc}); // false → after-if
    B(cur).closed = true;

    buildBody(thn, t, a);
    if (els)
      buildBody(els, e, a);
    cur = a;
  }

  void buildWhile(ir::Node* s, unsigned& cur) {
    ir::Node* cond = kidAt(s, 0);
    ir::Node* bodyK = kidAt(s, 1);

    unsigned h = newBlock("while.cond");
    unsigned body = newBlock("while.body");
    unsigned after = newBlock("after-while");

    ensureOpen(cur);
    B(cur).succs.push_back({h, condText(cond), cond ? cond->loc : ir::SourceLocation{}});
    B(cur).closed = true;

    loops_.push_back({h, after});
    buildBody(bodyK, body, h); // open body -> back edge to cond
    loops_.pop_back();

    ir::SourceLocation condLoc = cond ? cond->loc : ir::SourceLocation{};
    B(h).succs.push_back({body, condText(cond), condLoc});
    B(h).succs.push_back({after, "exit", condLoc});
    B(h).closed = true;
    cur = after;
  }

  void buildDo(ir::Node* s, unsigned& cur) {
    ir::Node* bodyK = kidAt(s, 0);
    ir::Node* cond = kidAt(s, 1);

    unsigned body = newBlock("do.body");
    unsigned h = newBlock("do.cond");
    unsigned after = newBlock("after-do");

    ensureOpen(cur);
    B(cur).succs.push_back({body, "", s->loc});
    B(cur).closed = true;

    loops_.push_back({h, after});
    buildBody(bodyK, body, h);
    loops_.pop_back();

    ir::SourceLocation condLoc = cond ? cond->loc : ir::SourceLocation{};
    B(h).succs.push_back({body, condText(cond), condLoc});
    B(h).succs.push_back({after, "exit", condLoc});
    B(h).closed = true;
    cur = after;
  }

  void buildFor(ir::Node* s, unsigned& cur) {
    // Children in source order: init?, cond?, inc?, body(compound, last).
    std::vector<ir::Node*> parts;
    for (ir::Node* k : s->kids) {
      if (k)
        parts.push_back(k);
    }
    ir::Node* init = nullptr;
    ir::Node* cond = nullptr;
    ir::Node* inc = nullptr;
    ir::Node* bodyK = nullptr;

    if (!parts.empty() && parts.back()->kind == ir::Node::Kind::Compound) {
      bodyK = parts.back();
      parts.pop_back();
    }
    if (!parts.empty() && parts.front()->kind == ir::Node::Kind::DeclStmt) {
      init = parts.front();
      parts.erase(parts.begin());
    }
    if (parts.size() == 3) {
      init = parts[0];
      cond = parts[1];
      inc = parts[2];
    } else if (parts.size() == 2) {
      cond = parts[0];
      inc = parts[1];
    } else if (parts.size() == 1) {
      cond = parts[0];
    }

    unsigned h = newBlock("for.cond");
    unsigned incB = newBlock("for.inc");
    unsigned bodyB = newBlock("for.body");
    unsigned after = newBlock("after-for");

    ensureOpen(cur);
    if (init)
      addStmt(cur, init);
    B(cur).succs.push_back({h, condText(cond), cond ? cond->loc : ir::SourceLocation{}});
    B(cur).closed = true;

    loops_.push_back({incB, after});
    buildBody(bodyK, bodyB, incB);
    loops_.pop_back();

    if (inc)
      addStmt(incB, inc);
    B(incB).succs.push_back({h, "increment", inc ? inc->loc : ir::SourceLocation{}});
    B(incB).closed = true;

    ir::SourceLocation condLoc = cond ? cond->loc : ir::SourceLocation{};
    B(h).succs.push_back({bodyB, condText(cond), condLoc});
    B(h).succs.push_back({after, "exit", condLoc});
    B(h).closed = true;
    cur = after;
  }

  void buildSwitch(ir::Node* s, unsigned& cur) {
    ir::Node* cond = kidAt(s, 0);
    ir::Node* bodyK = kidAt(s, 1);

    unsigned d = newBlock("switch");
    unsigned after = newBlock("after-switch");

    ensureOpen(cur);
    B(cur).succs.push_back({d, condText(cond), cond ? cond->loc : ir::SourceLocation{}});
    B(cur).closed = true;
    switches_.push_back(after);

    // Flatten the switch body into case segments. libclang nests only the
    // first statement inside a CaseStmt ([case-expr, sub-stmt]); trailing
    // siblings (break, further statements) belong to the current segment.
    struct Seg {
      ir::Node* marker = nullptr;
      std::vector<ir::Node*> stmts;
    };
    std::vector<Seg> segs;
    if (bodyK) {
      std::vector<ir::Node*> top;
      if (bodyK->kind == ir::Node::Kind::Compound) {
        top = bodyK->kids;
      } else {
        top.push_back(bodyK);
      }
      for (ir::Node* k : top) {
        if (!k)
          continue;
        if (k->kind == ir::Node::Kind::Case || k->kind == ir::Node::Kind::Default) {
          segs.push_back({k, {}});
          ir::Node* sub = nullptr;
          for (ir::Node* kk : k->kids) {
            if (kk->kind == ir::Node::Kind::IntegerLiteral) {
              if (!k->intValue)
                k->intValue = kk->intValue;
              continue;
            }
            sub = kk; // last non-literal child is the sub-statement
          }
          if (sub)
            segs.back().stmts.push_back(sub);
        } else if (!segs.empty()) {
          segs.back().stmts.push_back(k);
        }
        // Statements before the first case label are dropped (rare).
      }
    }

    std::vector<unsigned> caseBlocks;
    for (const Seg& seg : segs) {
      caseBlocks.push_back(
          newBlock(seg.marker->kind == ir::Node::Kind::Default ? "default" : "case"));
    }

    for (size_t i = 0; i < segs.size(); ++i) {
      const Seg& seg = segs[i];
      unsigned cb = caseBlocks[i];
      addStmt(cb, seg.marker);

      std::string edgeLabel =
          seg.marker->kind == ir::Node::Kind::Default
              ? "default"
              : ("case " + (seg.marker->intValue ? std::to_string(*seg.marker->intValue) : "?"));
      B(d).succs.push_back({cb, edgeLabel, seg.marker->loc});

      for (ir::Node* st : seg.stmts) {
        if (st->kind == ir::Node::Kind::Compound) {
          buildCompound(st, cb);
        } else {
          dispatch(st, cb);
        }
      }
    }

    // Fallthrough: an open case flows into the next case block (or the exit).
    for (size_t i = 0; i < caseBlocks.size(); ++i) {
      unsigned cb = caseBlocks[i];
      if (!B(cb).closed) {
        unsigned next = (i + 1 < caseBlocks.size()) ? caseBlocks[i + 1] : after;
        B(cb).succs.push_back({next, "fallthrough", ir::SourceLocation{}});
        B(cb).closed = true;
      }
    }

    switches_.pop_back();
    cur = after;
  }

  void resolvePendingGotos() {
    for (const PendingGoto& p : pending_) {
      auto it = labelToBlock_.find(p.label);
      if (it != labelToBlock_.end()) {
        B(p.block).succs.push_back({it->second, "goto " + p.label, p.loc});
        B(p.block).closed = true;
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