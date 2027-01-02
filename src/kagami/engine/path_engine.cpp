// src/kagami/engine/path_engine.cpp — exploration: blocks, edges, loops,
// state merging, exits.

#include "engine/engine_impl.h"
#include "engine/external_models.h"

#include <climits>
#include <iterator>

namespace kagami::engine {

using K = ir::Node::Kind;
using midend::CfgBlock;
using midend::CfgEdge;
using midend::EdgeKind;

bool isAssignOp(const std::string& op) {
  return op == "=" || op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
         op == "&=" || op == "|=" || op == "^=" || op == "<<=" || op == ">>=";
}

bool isComparisonOp(const std::string& op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

const ir::Node* strip(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::ExprStmt) &&
         n->kids.size() == 1 && n->kids.front())
    n = n->kids.front();
  return n;
}

bool isPrefix(const ir::Node& unary) {
  // The leftmost token of the operand: `s->n` is located at `n`.
  const ir::Node* first = unary.kids.empty() ? nullptr : unary.kids.front();
  while (first && !first->kids.empty() && first->kids.front() &&
         first->kids.front()->loc.offset < first->loc.offset)
    first = first->kids.front();
  return first && unary.loc.offset < first->loc.offset;
}

bool isPointerType(const ir::Type* t) { return t && t->isPointer; }

bool isArrayType(const ir::Type* t) {
  return t && (t->canonicalKind == ir::Type::Kind::ConstantArray ||
               t->canonicalKind == ir::Type::Kind::IncompleteArray ||
               t->canonicalKind == ir::Type::Kind::Array);
}

bool isRecordType(const ir::Type* t) { return t && t->canonicalKind == ir::Type::Kind::Record; }

bool isReferenceType(const ir::Type* t) {
  return t && t->canonicalKind == ir::Type::Kind::Pointer && !t->isPointer;
}

bool isFloatType(const ir::Type* t) {
  return t &&
         (t->canonicalKind == ir::Type::Kind::Float || t->canonicalKind == ir::Type::Kind::Double ||
          t->canonicalKind == ir::Type::Kind::LongDouble);
}

const ir::Type* typeOf(const ir::Node* n) {
  while (n && !n->type && n->kids.size() == 1)
    n = n->kids.front();
  return n ? n->type : nullptr;
}

Limits limitsForLevel(analysis::CheckLevel level) {
  Limits l;
  if (level == analysis::CheckLevel::Fast) {
    l.statesPerBlock = 8;
    l.steps = 2000;
    l.forks = 16;
    l.depth = 2;
    l.calleeSteps = 500;
    l.inlineSteps = 2000;
  } else if (level == analysis::CheckLevel::Deep) {
    l.statesPerBlock = 192;
    l.steps = 200000;
    l.forks = 256;
    l.depth = 6;
    l.calleeSteps = 20000;
    l.inlineSteps = 200000;
    l.calleeStates = 16;
    l.calleeReturns = 12;
  }
  return l;
}

namespace {

void walkNodes(const ir::Node& n, const std::function<void(const ir::Node&)>& visit) {
  visit(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      walkNodes(*k, visit);
  }
  for (const ir::Node* k : n.refCaptures)
    visit(*k);
}

} // namespace

Engine::Engine(const midend::Cfg& cfg, const ir::Node& fn, const std::vector<Hooks*>& hooks,
               const RunOptions& options)
    : cfg_(cfg), fn_(fn), hooks_(hooks), options_(options), universe_(std::make_shared<Universe>()),
      u_(*universe_) {
  context_.engine_ = this;
  result_.defects.resize(hooks_.size());
  result_.sites.resize(hooks_.size());
  reported_.resize(hooks_.size());
}

namespace {

/// Does `n` hold a call of strlen or one like it?
bool measuresString(const ir::Node& n) {
  bool found = false;
  walkNodes(n, [&](const ir::Node& node) {
    if (node.kind != K::Call || node.kids.empty())
      return;
    const ir::Node* callee = strip(node.kids.front());
    const TransferModel* t = callee ? findTransfer(callee->name) : nullptr;
    found = found || (t && t->op == Transfer::Length);
  });
  return found;
}

} // namespace

void Engine::collectDeclarations(const ir::Node& fn) {
  if (own_.count(&fn))
    return;
  std::set<int>& own = own_[&fn];
  explored_.push_back(&fn);
  std::vector<const ir::Node*> declared;
  bool jumps = false;
  // Allocation sites are numbered in the order the functions are explored.
  walkNodes(fn, [&](const ir::Node& n) {
    jumps = jumps || n.kind == K::Goto || n.kind == K::Switch;
    if (n.kind == K::DeclStmt) {
      for (const ir::Node* k : n.kids) {
        if (k && k->kind == K::Var && k->declId >= 0 && !k->hasStaticStorage && !k->isImplicit)
          declared.push_back(k);
      }
    }
    if (n.declId >= 0 && (n.kind == K::Var || n.kind == K::ParmVar)) {
      names_[n.declId] = n.name;
      decls_[n.declId] = &n;
      if (!n.hasStaticStorage) {
        locals_.insert(n.declId);
        own.insert(n.declId);
      }
    } else if (n.declId >= 0 && n.kind == K::DeclRef) {
      names_.emplace(n.declId, n.name);
    } else if (n.declId >= 0 && n.kind == K::MemberRef) {
      fields_.emplace(n.declId, n.name);
    }
    if (n.kind == K::Unary && n.opSpelling == "&" && !n.kids.empty()) {
      const ir::Node* target = strip(n.kids.front());
      if (target && target->kind == K::DeclRef)
        addressTaken_.insert(target->declId);
    }
    if (n.kind == K::ForRange && n.kids.size() >= 2) {
      walked_.insert(n.kids[n.kids.size() - 2]);
      for (size_t i = 0; i + 2 < n.kids.size(); ++i)
        ranges_[n.kids[i]->declId] = n.kids[n.kids.size() - 2];
    }
    if (n.kind == K::Var && n.declId >= 0 && measuresString(n))
      measured_.insert(n.declId);
    if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2 &&
        measuresString(*n.kids.back())) {
      const ir::Node* target = strip(n.kids.front());
      if (target && target->kind == K::DeclRef)
        measured_.insert(target->declId);
    }
    if (((n.kind == K::Binary && isAssignOp(n.opSpelling)) ||
         (n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--"))) &&
        !n.kids.empty()) {
      // `s[i].x = v` writes `s[i]` too; `p->x = v` does not write `p`.
      for (const ir::Node* t = strip(n.kids.front()); t;) {
        written_.insert(t);
        if (t->kind != K::MemberRef || t->kids.empty() || isPointerType(typeOf(t->kids.front())))
          break;
        t = strip(t->kids.front());
      }
    }
    // Allocation sites are numbered in source order.
    bool file = false, allocates = n.kind == K::New;
    if (n.kind == K::Call && !n.kids.empty()) {
      const ir::Node* callee = strip(n.kids.front());
      const FunctionModel* m = callee ? findModel(callee->name) : nullptr;
      if (!m && callee && !bodyOf(callee->declId, callee->name))
        m = findExternalModel(callee->name, options_.models);
      if (m) {
        allocates = m->allocates != Family::None || m->reallocates;
        file = isResource(m->allocates);
      }
    }
    if (allocates && !sites_.count(&n)) {
      sites_[&n] = file ? ++resourceSites_ : ++heapSites_;
      for (int instance = 1; instance <= 2; ++instance)
        tokens_[u_.region(RegionKind::Heap, 0, n.id, instance)] =
            (file ? "res" : "heap") + std::to_string(sites_[&n]);
    }
  });
  if (jumps)
    skippable_[&fn] = std::move(declared);
  watchConditions(fn);
}

/// The natural loop of every back edge. A jump into a loop makes the walk
/// reach further back, which only forgets more.
void Engine::findLoops(const midend::Cfg& cfg, Shape& f) {
  const std::vector<CfgBlock>& blocks = cfg.blocks;
  std::vector<std::vector<unsigned>> preds(blocks.size());
  for (const CfgBlock& b : blocks) {
    for (const CfgEdge& e : b.succs)
      preds[e.target].push_back(b.id);
  }
  std::map<unsigned, std::set<unsigned>> bodies;
  for (const auto& [latch, header] : f.backEdges) {
    std::set<unsigned>& body = bodies[header];
    body.insert(header);
    std::vector<unsigned> todo{latch};
    while (!todo.empty()) {
      const unsigned b = todo.back();
      todo.pop_back();
      if (body.insert(b).second)
        todo.insert(todo.end(), preds[b].begin(), preds[b].end());
    }
  }
  for (const auto& [header, body] : bodies) {
    std::vector<const ir::Node*>& code = f.loopBodies[header];
    for (const unsigned b : body) {
      code.insert(code.end(), blocks[b].stmts.begin(), blocks[b].stmts.end());
      if (blocks[b].cond)
        code.push_back(blocks[b].cond);
      // The range-for variable is declared by the statement itself.
      if (blocks[b].branch && blocks[b].branch->kind == K::ForRange)
        code.push_back(blocks[b].branch);
    }
  }
}

const Shape& Engine::shapeOf(const midend::Cfg& cfg) {
  std::unique_ptr<Shape>& slot = shapes_[&cfg];
  if (slot)
    return *slot;
  slot = std::make_unique<Shape>();
  Shape& f = *slot;
  const std::vector<CfgBlock>& blocks = cfg.blocks;
  const size_t n = blocks.size();
  f.order.assign(n, 0);
  f.live.assign(n, {});
  if (!n)
    return f;

  // Depth-first: back edges and reverse postorder.
  std::vector<int> mark(n, 0); // 1: on the stack, 2: done
  std::vector<std::pair<unsigned, size_t>> stack{{0, 0}};
  mark[0] = 1;
  std::vector<unsigned> postorder;
  while (!stack.empty()) {
    const unsigned b = stack.back().first;
    const size_t next = stack.back().second++;
    if (next >= blocks[b].succs.size()) {
      mark[b] = 2;
      postorder.push_back(b);
      stack.pop_back();
      continue;
    }
    const unsigned t = blocks[b].succs[next].target;
    if (mark[t] == 1) {
      f.backEdges.insert({b, t});
    } else if (mark[t] == 0) {
      mark[t] = 1;
      stack.push_back({t, 0});
    }
  }
  for (size_t i = 0; i < postorder.size(); ++i)
    f.order[postorder[i]] = static_cast<int>(postorder.size() - i);
  findLoops(cfg, f);

  for (const CfgBlock& b : blocks) {
    const auto use = [&](const ir::Node& node) {
      if ((node.kind == K::DeclRef || node.kind == K::Var) && node.declId >= 0)
        f.live[b.id].insert(node.declId);
    };
    for (const ir::Node* s : b.stmts)
      walkNodes(*s, use);
    if (b.cond)
      walkNodes(*b.cond, use);
  }
  for (bool changed = true; changed;) {
    changed = false;
    for (unsigned b : postorder) {
      for (const CfgEdge& e : blocks[b].succs) {
        const size_t before = f.live[b].size();
        f.live[b].insert(f.live[e.target].begin(), f.live[e.target].end());
        changed = changed || f.live[b].size() != before;
      }
    }
  }
  return f;
}

bool Engine::step() {
  if (options_.budget) {
    if (options_.budget->exhausted()) {
      result_.budgetExhausted = true;
      truncate();
      stopped_ = true;
      return false;
    }
    options_.budget->consume();
  }
  if (frame_->depth > 0) { // callees have a budget of their own
    if (inlineSteps_ >= frame_->stepLimit) {
      frame_->outOfSteps = true;
      frame_->failedBySteps = frame_->failedBySteps || !frame_->failed;
      truncate();
      return false;
    }
    ++inlineSteps_;
    return true;
  }
  if (result_.steps >= options_.limits.steps) {
    truncate();
    stopped_ = true;
    return false;
  }
  ++result_.steps;
  return true;
}

void Engine::explore(Frame& f, std::vector<State> initial) {
  if (f.cfg->blocks.empty())
    return;
  f.visited.resize(f.cfg->blocks.size());
  f.plain.assign(f.cfg->blocks.size(), 0);
  for (State& st : initial)
    f.work[{f.shape->order[0], f.sequence++}] = {0, std::move(st)};
  while (!f.work.empty() && !stopped_ && !f.outOfSteps) {
    auto node = f.work.extract(f.work.begin());
    processBlock(f, node.mapped().first, std::move(node.mapped().second));
  }
}

void Engine::processBlock(Frame& f, unsigned block, State state) {
  collect(state, options_.keepExitStates ? nullptr : &f.shape->live[block], f.own);
  if (!f.visited[block].insert(fingerprint(state)).second)
    return; // an equivalent state was explored from here
  // Iterations run through are bounded by their number, not by this.
  // A test of input text meets every character in several ways; given up, the
  // call would lose the checks it makes.
  f.readsInput =
      f.readsInput ||
      (f.depth > 0 && std::any_of(state.taint.values.begin(), state.taint.values.end(),
                                  [](const auto& t) { return t.second.has(Taint::kCharacter); }));
  const size_t allowed = f.depth > 0
                             ? std::min(options_.limits.statesPerBlock,
                                        options_.limits.calleeStates * (f.readsInput ? 4 : 1))
                             : options_.limits.statesPerBlock;
  const bool through = std::any_of(state.loops.begin(), state.loops.end(), [](const auto& l) {
    return l.second.count > 2 && !l.second.widened;
  });
  if (through
          ? f.visited[block].size() > allowed + 2 * static_cast<size_t>(options_.limits.iterations)
          : ++f.plain[block] > allowed) {
    truncate();
    return;
  }
  ++result_.states;

  std::vector<State> states;
  states.push_back(std::move(state));
  for (const ir::Node* s : f.cfg->blocks[block].stmts) {
    std::vector<State> next;
    for (State& st : states) {
      if (!step())
        return;
      std::vector<State> after = exec(f, std::move(st), s);
      next.insert(next.end(), std::make_move_iterator(after.begin()),
                  std::make_move_iterator(after.end()));
    }
    states = std::move(next);
    if (states.size() > options_.limits.forks) {
      states.erase(states.begin() + options_.limits.forks, states.end());
      truncate();
    }
  }
  for (State& st : states) {
    leaveBlock(f, block, std::move(st));
  }
}

void Engine::leaveBlock(Frame& f, unsigned block, State state) {
  const CfgBlock& b = f.cfg->blocks[block];
  bool normal = false, exceptions = false;
  for (const CfgEdge& e : b.succs) {
    if (e.kind != EdgeKind::Exception) {
      normal = true;
      continue;
    }
    exceptions = true;
    State thrown = state;
    clobber(thrown); // the throwing statement may have run in part
    follow(f, block, e, std::move(thrown));
  }
  if (!normal) {
    const ir::Node* last = b.stmts.empty() ? nullptr : strip(b.stmts.back());
    if (f.cfg->fallthroughExit == block) {
      for (State& left : leaveScope(f, std::move(state), nullptr))
        exitPath(std::move(left), ExitKind::EndOfBody, f.fn,
                 f.depth > 0 ? fresh("(result)", nullptr) : Value{});
    } else if (last && last->kind == K::Throw && !exceptions) {
      exitPath(std::move(state), ExitKind::Throw, last, Value{});
    }
    return;
  }

  if (b.cond && b.branch && b.branch->kind == K::Switch) {
    if (!step())
      return;
    // Case labels are converted to the promoted type of the selector.
    const auto selector = midend::intTypeOf(typeOf(b.cond));
    const midend::IntType label_t =
        selector ? midend::promoteType(*selector) : midend::IntType{32, true, false};
    // Without a `default` nothing is left once every enumerator has a case.
    const bool exhaustive = coversEnum(b);
    for (Out& o : eval(std::move(state), b.cond)) {
      std::vector<std::pair<const CfgEdge*, State>> taken;
      for (const CfgEdge& e : b.succs) {
        if (e.kind != EdgeKind::Case && e.kind != EdgeKind::Default)
          continue;
        if (exhaustive && e.kind == EdgeKind::Default && e.cond != "default")
          continue;
        State st = o.state;
        bool feasible = true;
        const auto matches = [&](const ir::Node* label, bool truth) {
          if (label && label->intValue) {
            const auto bits = static_cast<std::uint64_t>(*label->intValue);
            const Value want = Value::integer(midend::normalizeInt(bits, label_t), label_t);
            feasible = feasible && assume(st, "==", o.value, want, truth);
          }
        };
        if (e.kind == EdgeKind::Case) {
          matches(e.caseStmt, true);
        } else {
          for (const CfgEdge& other : b.succs) {
            if (other.kind == EdgeKind::Case)
              matches(other.caseStmt, false);
          }
        }
        if (!feasible)
          continue;
        PathEvent ev;
        ev.kind = PathEvent::Kind::Branch;
        ev.node = b.cond;
        ev.stmt = b.branch;
        ev.taken = true;
        declRefs(b.cond, ev.sources);
        ev.text = exprText(b.cond) + ": " + (e.cond.empty() ? "default" : e.cond);
        record(st, std::move(ev));
        taken.emplace_back(&e, std::move(st));
      }
      for (auto& [e, st] : taken) {
        st.splits += taken.size() > 1;
        follow(f, block, *e, std::move(st));
      }
    }
    return;
  }

  if (b.cond) {
    if (!step())
      return;
    State before = state;
    const bool loop = b.branch && (b.branch->kind == K::For || b.branch->kind == K::While);
    // A call in the condition may run a body with conditions of its own.
    const ir::Node* outerLoop = loop_;
    const bool outerUnentered = unentered_;
    loop_ = loop ? b.branch : nullptr;
    unentered_ = loop && !state.loops.find(block);
    Conds outs = condition(std::move(state), b.cond, b.branch);
    if (b.branch && b.branch->kind == K::If && f.depth == 0)
      logCondition(before, b.cond, b.branch, outs);
    loop_ = outerLoop;
    unentered_ = outerUnentered;
    if (fromMacro(b.branch))
      onlyAssumed(outs, before);
    unlinked(outs, b.branch);
    const bool either =
        std::any_of(outs.begin(), outs.end(), [](const auto& c) { return c.truth; });
    const auto body = f.shape->loopBodies.find(block);
    for (CondOut& c : outs) {
      noteOutcome(c.state, b.branch, c.truth);
      if (loop && !c.truth && !before.loops.find(block)) {
        unproven(c.state, before);
        if (either && body != f.shape->loopBodies.end())
          skipped(c.state, before, body->second, b.cond);
      }
      // Leaving a loop that was run through: entering it again starts anew.
      if (!c.truth && options_.program) {
        const auto done = [&](unsigned head) {
          if (const Loop* l = c.state.loops.find(head); l && !l->widened)
            c.state.loops.erase(head);
        };
        done(block);
        for (const CfgEdge& e : b.succs) {
          if (f.shape->backEdges.count({block, e.target})) // do-while
            done(e.target);
        }
      }
      for (const CfgEdge& e : b.succs) {
        if (e.kind == (c.truth ? EdgeKind::True : EdgeKind::False))
          follow(f, block, e, c.state);
      }
    }
    return;
  }

  // A range-for over a non-empty array runs its body before it can leave. So
  // does one over text from outside: an empty text holds nothing to fear.
  bool first = false;
  if (b.branch && b.branch->kind == K::ForRange && !state.loops.find(block) &&
      b.branch->kids.size() >= 2) {
    const ir::Type* range = typeOf(b.branch->kids[b.branch->kids.size() - 2]);
    first = isArrayType(range) && range->arraySize && *range->arraySize > 0;
    if (!first && !state.taint.text.empty()) {
      const RegionId text = namedObject(state, b.branch->kids[b.branch->kids.size() - 2], 0);
      first = text && regionTaint(state, text);
    }
  }
  std::vector<const CfgEdge*> next;
  for (const CfgEdge& e : b.succs) {
    if (e.kind != EdgeKind::Exception && !(first && e.cond == "exit"))
      next.push_back(&e);
  }
  state.splits += next.size() > 1;
  for (const CfgEdge* e : next)
    follow(f, block, *e, state);
}

/// A loop that did not run says nothing about its bound: limits known only
/// from that prune paths but are not evidence (Facts::openLow, openHigh).
void Engine::unproven(State& after, const State& before) {
  std::vector<SymId> narrowed;
  for (const auto& [s, facts] : after.facts) {
    const Facts* was = before.facts.find(s);
    if (facts.range && (!was || !was->range || !(*was->range == *facts.range)))
      narrowed.push_back(s);
  }
  for (const SymId s : narrowed) {
    const Facts* was = before.facts.find(s);
    Facts& facts = after.facts[s];
    facts.openLow = facts.openLow || !was || !was->range || was->range->lo != facts.range->lo;
    facts.openHigh = facts.openHigh || !was || !was->range || was->range->hi != facts.range->hi;
  }
}

/// `i < n`: a condition that counts towards a bound.
bool Engine::counting(const ir::Node* cond) {
  const ir::Node* c = cond ? strip(cond) : nullptr;
  if (!c || c->kind != K::Binary || c->kids.size() < 2)
    return false;
  if (c->opSpelling == "&&")
    return counting(c->kids[0]) || counting(c->kids[1]);
  return isComparisonOp(c->opSpelling) && c->opSpelling != "==";
}

void Engine::follow(Frame& f, unsigned from, const CfgEdge& e, State state) {
  if (f.shape->backEdges.count({from, e.target})) {
    state.tested.clear(); // another iteration may find the world changed
    Loop& loop = state.loops[e.target];
    if (++loop.count >= 2) {
      // With a bound the path decides, the loop runs as it is: the last
      // iteration did not fork, and this function has steps to spare.
      const bool bounded =
          counting(f.cfg->blocks[from].cond) || counting(f.cfg->blocks[e.target].cond);
      const bool spare = f.depth > 0 ? inlineSteps_ + options_.limits.calleeSteps / 4 < f.stepLimit
                                     : result_.steps < options_.limits.steps / 4;
      if (options_.program && !loop.widened && bounded && spare && loop.splits == state.splits &&
          loop.count <= options_.limits.iterations) {
        result_.contextual = true;
      } else {
        // Two iterations were explored as they are; from here on whatever the
        // loop modifies is unknown, which covers any number of further ones.
        loop.count = 2;
        loop.widened = true;
        const auto body = f.shape->loopBodies.find(e.target);
        if (body != f.shape->loopBodies.end())
          widen(state, body->second, f.cfg->blocks[e.target].cond, f.cfg->blocks[from].stmts);
        result_.widened = true;
      }
    }
    if (Loop* l = state.loops.find(e.target))
      l->splits = state.splits;
  }
  f.work.emplace(std::make_pair(f.shape->order[e.target], ++f.sequence),
                 std::make_pair(e.target, std::move(state)));
}

namespace {

/// The constant a loop test compares with: a literal, `sizeof`, or one over the other.
std::optional<long long> limitOf(const ir::Node* n) {
  n = strip(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::IntegerLiteral && n->intValue)
    return static_cast<long long>(*n->intValue);
  if (n->kind == K::SizeOf && n->sizeValue)
    return static_cast<long long>(*n->sizeValue);
  if (n->kind == K::Binary && n->opSpelling == "/" && n->kids.size() == 2) {
    const auto a = limitOf(n->kids[0]), b = limitOf(n->kids[1]);
    if (a && b && *b > 0)
      return *a / *b;
  }
  return std::nullopt;
}

/// The largest value `decl` can have where `test && ...` is evaluated, when it
/// only steps by one and every step comes after the test: `j < 8` allows 8.
std::optional<long long> stepsTo(const ir::Node* test, int decl) {
  test = strip(test);
  if (!test || test->kind != K::Binary || test->kids.size() != 2)
    return std::nullopt;
  if (test->opSpelling == "&&") {
    const auto a = stepsTo(test->kids[0], decl);
    return a ? a : stepsTo(test->kids[1], decl);
  }
  const bool below = test->opSpelling == "<" || test->opSpelling == "<=";
  if (!below && test->opSpelling != ">" && test->opSpelling != ">=")
    return std::nullopt;
  const ir::Node* counter = strip(test->kids[below ? 0 : 1]);
  if (!counter || counter->kind != K::DeclRef || counter->declId != decl)
    return std::nullopt;
  const auto limit = limitOf(test->kids[below ? 1 : 0]);
  if (!limit || *limit < 0 || *limit >= LLONG_MAX / 2)
    return std::nullopt;
  return test->opSpelling.size() == 2 ? *limit + 1 : *limit;
}

bool isOneStep(const ir::Node& n) {
  if (n.kids.empty())
    return false;
  if (n.kind == K::Unary)
    return n.opSpelling == "++";
  if (n.kind != K::Binary || n.opSpelling != "+=" || n.kids.size() != 2)
    return false;
  return limitOf(n.kids[1]) == 1;
}

} // namespace

void Engine::widen(State& st, const std::vector<const ir::Node*>& code, const ir::Node* test,
                   const std::vector<ir::Node*>& latch) {
  std::set<int> written;
  std::map<int, int> writes; ///< declId → places in the loop that write it
  std::set<int> stepped;     ///< stepped by one right before the back edge
  for (const ir::Node* n : latch) {
    walkNodes(*n, [&](const ir::Node& s) {
      if (!isOneStep(s))
        return;
      const ir::Node* target = strip(s.kids.front());
      if (target && target->kind == K::DeclRef && target->declId >= 0)
        stepped.insert(target->declId);
    });
  }
  bool memory = false;
  std::map<int, int> direction; ///< declId → 1 only grows, -1 only shrinks, 0 either
  const auto step = [&](int decl, int way) {
    const auto [it, added] = direction.emplace(decl, way);
    if (!added && it->second != way)
      it->second = 0;
  };
  // For string lengths, more exactly: storing into an element of a named array
  // and calls that only read a string leave the other strings alone.
  std::set<int> arrays;
  bool strings = false;
  const auto note = [&](const ir::Node& n) {
    const bool write = (n.kind == K::Binary && isAssignOp(n.opSpelling)) ||
                       (n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--"));
    if (write && !n.kids.empty()) {
      const ir::Node* target = strip(n.kids.front());
      if (target && target->kind == K::DeclRef && target->declId >= 0) {
        written.insert(target->declId);
        int way = n.opSpelling == "++" ? 1 : n.opSpelling == "--" ? -1 : 0;
        if ((n.opSpelling == "+=" || n.opSpelling == "-=") && n.kids.size() > 1) {
          const ir::Node* by = strip(n.kids[1]);
          if (by && by->kind == K::IntegerLiteral && by->intValue && *by->intValue >= 0)
            way = n.opSpelling == "+=" ? 1 : -1;
        }
        step(target->declId, way);
        ++writes[target->declId];
      } else {
        memory = true;
        const ir::Node* base = target && target->kind == K::ArraySubscript && !target->kids.empty()
                                   ? strip(target->kids.front())
                                   : nullptr;
        if (base && base->kind == K::DeclRef && base->declId >= 0 && isArrayType(base->type))
          arrays.insert(base->declId);
        else
          strings = true;
      }
    }
    if (n.kind == K::Unary && n.opSpelling == "&" && !n.kids.empty()) {
      const ir::Node* target = strip(n.kids.front());
      if (target && target->kind == K::DeclRef) {
        written.insert(target->declId);
        step(target->declId, 0);
      }
    }
    if (n.kind == K::Var && n.declId >= 0) {
      written.insert(n.declId);
      step(n.declId, 0);
    }
    if (n.kind == K::Call || n.kind == K::New || n.kind == K::Delete || n.kind == K::Construct ||
        n.kind == K::Lambda) {
      const ir::Node* callee =
          n.kind == K::Call && !n.kids.empty() ? strip(n.kids.front()) : nullptr;
      const TransferModel* t = callee ? findTransfer(callee->name) : nullptr;
      // strlen and strcmp only read: what a loop with them knows stays.
      if (!t || (t->op != Transfer::Length && t->op != Transfer::Strings))
        memory = strings = true;
    }
  };
  for (const ir::Node* n : code)
    walkNodes(*n, note);

  // A counter stays on its side of the value it has now. That prunes paths
  // (`i < 0` after `i++`) but says nothing about how far it gets.
  std::vector<std::pair<RegionId, Value>> counters;
  for (const auto& [decl, way] : direction) {
    if (!way || addressTaken_.count(decl))
      continue;
    const RegionId region = u_.region(RegionKind::Local, 0, decl);
    const Value* v = st.store.find(region);
    const auto type = v ? intTypeOfValue(*v) : std::nullopt;
    const auto now = type ? knownRange(st, *v) : std::nullopt;
    if (!now)
      continue;
    // A counter that steps by one after `j < N` is at most N at the loop head.
    std::optional<long long> top;
    if (way > 0 && writes[decl] == 1 && stepped.count(decl))
      top = stepsTo(test, decl);
    if (top && (now->hi > *top || now->lo < 0))
      top.reset();
    if (!type->isSigned && !top)
      continue;
    midend::IntRange range = midend::typeRange(*type);
    // Only -1, 0 and 1 are kept: the next round's `i + 1` has a range one
    // step further, and the loop state would never repeat.
    // On the function's own only "not negative" is kept (`plane < n` then says
    // `n > 0`): more would make `c < 1` after `c++` a condition that is always
    // false.
    if (!options_.program) {
      if (!top && (way < 0 || now->lo < 0))
        continue;
      range.lo = 0;
    } else if (way > 0 && now->lo >= -1) {
      range.lo = std::min<long long>(now->lo, 1);
    } else if (way < 0 && now->hi <= 1) {
      range.hi = std::max<long long>(now->hi, -1);
    }
    if (top)
      range.hi = std::min(range.hi, *top);
    SymInfo info;
    info.op = "(counter)";
    info.type = *type;
    const Value next = Value::sym(u_.newSym(std::move(info)));
    Facts& f = st.facts[next.id];
    f.range = range;
    f.openLow = f.openHigh = true;
    counters.emplace_back(region, next);
  }

  // A flag keeps the value this path gave it: there are only so many.
  const std::set<int> flags = flagsOf(code);
  std::vector<std::pair<RegionId, const ir::Type*>> cursors;
  for (const int decl : guardedCursors(code)) {
    const RegionId region = u_.region(RegionKind::Local, 0, decl);
    const Value* v = st.store.find(region);
    const auto it = decls_.find(decl);
    if (v && nullness(st, *v) == Nullness::NonNull && !addressTaken_.count(decl) &&
        it != decls_.end())
      cursors.emplace_back(region, it->second->type);
  }

  if (memory)
    countsChanged(st);
  std::vector<RegionId> gone;
  for (const auto& [region, value] : st.store) {
    const Region& r = u_.get(region);
    const Region root = u_.get(r.root);
    const bool local = root.kind == RegionKind::Local;
    if (local && region == r.root && flags.count(root.key) && !addressTaken_.count(root.key))
      continue;
    const bool changed = (local && written.count(root.key)) ||
                         (memory && (!local || region != r.root || addressTaken_.count(root.key) ||
                                     st.escaped(r.root)));
    if (changed)
      gone.push_back(region);
  }
  keepAliased(st, gone, written);
  for (RegionId region : gone) {
    const Value v = *st.store.find(region);
    // Losing track of a pointer is our imprecision, not a leak of the program.
    const RegionId to = v.kind == Value::Kind::Addr ? v.id : v.isSym() ? u_.sym(v.id).region : 0;
    if (to && u_.rootKind(to) == RegionKind::Heap)
      escapeRegion(st, to);
    st.store.erase(region);
  }
  for (const auto& [region, value] : counters) {
    st.store[region] = value;
    if (options_.program)
      result_.contextual = true;
  }
  for (const auto& [region, type] : cursors) {
    const Value v = fresh("(cursor)", type);
    st.facts[v.id].nullness = Nullness::NonNull;
    st.store[region] = v;
  }
  std::erase_if(st.uninit, [&](RegionId r) {
    const Region root = u_.get(u_.rootOf(r));
    return memory || (root.kind == RegionKind::Local && written.count(root.key));
  });
  st.strings.eraseIf([&](const auto& item) {
    const Region root = u_.get(u_.rootOf(item.first));
    const bool local = root.kind == RegionKind::Local;
    return strings || (memory && !local) ||
           (local && (written.count(root.key) || arrays.count(root.key)));
  });
  st.relations.clear();
  st.fresh.clear();
}

void Engine::keepAliased(const State& st, std::vector<RegionId>& gone,
                         const std::set<int>& written) const {
  const auto assigned = [&](RegionId region) {
    const Region& root = u_.get(u_.rootOf(region));
    return root.kind == RegionKind::Local && written.count(root.key) != 0;
  };
  std::unordered_set<SymId> held; // by variables the loop assigns nowhere
  const std::unordered_set<RegionId> lost(gone.begin(), gone.end());
  for (const auto& [region, value] : st.store) {
    if (value.isSym() && !lost.count(region) && u_.rootKind(region) == RegionKind::Local &&
        !assigned(region))
      held.insert(value.id);
  }
  std::erase_if(gone, [&](RegionId region) {
    const Value* v = st.store.find(region);
    return !assigned(region) && v->isSym() && held.count(v->id) != 0;
  });
}

/// Forget what no later statement can observe, so that paths can merge.
void Engine::collect(State& st, const std::set<int>* live, const std::set<int>* own) {
  std::unordered_set<RegionId> roots;
  std::unordered_set<SymId> syms;
  std::vector<RegionId> todo;
  const auto markRegion = [&](RegionId r) {
    if (r && roots.insert(u_.rootOf(r)).second)
      todo.push_back(u_.rootOf(r));
  };
  std::function<void(const Value&)> markValue = [&](const Value& v) {
    if (v.kind == Value::Kind::Addr || v.kind == Value::Kind::Aggregate) {
      markRegion(v.id);
    } else if (v.isSym() && syms.insert(v.id).second) {
      markRegion(u_.sym(v.id).region);
      for (const Value& a : u_.sym(v.id).args)
        markValue(a);
    }
  };
  std::unordered_map<RegionId, std::vector<Value>> inside;
  for (const auto& [region, value] : st.store) {
    const RegionId root = u_.rootOf(region);
    inside[root].push_back(value);
    const Region& r = u_.get(root);
    if (r.kind == RegionKind::Global || r.kind == RegionKind::This ||
        r.kind == RegionKind::Literal ||
        (r.kind == RegionKind::Local &&
         (!live || !own->count(r.key) || live->count(r.key) || st.escaped(root))))
      markRegion(root);
  }
  for (const auto& [region, object] : st.objects) {
    if (object.size) {
      markValue(object.size->first);
      markValue(object.size->second);
    }
  }
  // What a memset or strcpy said about a buffer outlives its stored characters.
  const auto holdsText = [&](RegionId region) {
    const RegionId root = u_.rootOf(region);
    const Region& r = u_.get(root);
    return roots.count(root) || r.kind == RegionKind::Global || r.kind == RegionKind::This ||
           // A callee keeps what is known of the caller's buffers.
           (r.kind == RegionKind::Local && (!live || !own->count(r.key) || live->count(r.key)));
  };
  for (const auto& [region, text] : st.strings) {
    if (holdsText(region))
      markValue(text.length);
  }
  while (!todo.empty()) {
    const RegionId root = todo.back();
    todo.pop_back();
    const auto it = inside.find(root);
    if (it == inside.end())
      continue;
    for (const Value& v : it->second)
      markValue(v);
  }
  st.store.eraseIf([&](const auto& item) { return !roots.count(u_.rootOf(item.first)); });
  st.objects.eraseIf([&](const auto& item) {
    return u_.get(item.first).kind == RegionKind::Pointee && !roots.count(item.first);
  });
  st.reallocs.eraseIf([&](const auto& item) { return !syms.count(item.first); });
  st.strings.eraseIf([&](const auto& item) { return !holdsText(item.first); });

  const auto observable = [&](const auto& self, SymId s, int depth) -> bool {
    const SymInfo& info = u_.sym(s);
    if (syms.count(s))
      return true;
    if (!info.interned || info.args.empty() || depth > 6)
      return false;
    return std::all_of(info.args.begin(), info.args.end(),
                       [&](const Value& a) { return !a.isSym() || self(self, a.id, depth + 1); });
  };
  st.facts.eraseIf([&](const auto& item) { return !observable(observable, item.first, 0); });
  st.taint.values.eraseIf([&](const auto& item) { return !observable(observable, item.first, 0); });
  st.taint.text.eraseIf([&](const auto& item) {
    if (!item.first)
      return false;
    const RegionId root = u_.rootOf(item.first);
    const Region& r = u_.get(root);
    if (r.kind == RegionKind::Local) // a callee keeps what is known of the caller's
      return live && own->count(r.key) && !live->count(r.key) && !roots.count(root) &&
             !st.escaped(root);
    return r.kind == RegionKind::Pointee && !roots.count(root);
  });
  std::erase_if(st.relations, [&](const Relation& r) {
    return (r.a.isSym() && !observable(observable, r.a.id, 0)) ||
           (r.b.isSym() && !observable(observable, r.b.id, 0));
  });
  if (live)
    std::erase_if(st.fresh, [&](int d) { return own->count(d) && !live->count(d); });
}

namespace {

/// Append-only binary key: fingerprints are built for every block visit.
class Key {
 public:
  Key() { bytes.reserve(512); }
  void put(std::uint64_t v) {
    char buffer[10];
    int n = 0;
    do {
      buffer[n++] = static_cast<char>((v & 0x7f) | (v > 0x7f ? 0x80 : 0));
      v >>= 7;
    } while (v);
    bytes.append(buffer, n);
  }
  std::string bytes;
};

/// Symbols numbered in the order they are first mentioned.
struct Numbering {
  std::vector<SymId> order;
  std::unordered_map<SymId, size_t> index;
  size_t of(SymId s) {
    const auto [it, added] = index.emplace(s, order.size());
    if (added)
      order.push_back(s);
    return it->second;
  }
};

class Describer {
 public:
  Describer(const Universe& u, const State& st) : u_(u), st_(st) {}

  void region(RegionId r) {
    if (!r || u_.get(u_.rootOf(r)).kind != RegionKind::Pointee) {
      key.put(r); // the same region has the same id on every path
      return;
    }
    for (; r; r = u_.get(r).parent) {
      const Region& g = u_.get(r);
      key.put(static_cast<std::uint64_t>(g.kind) + 1);
      key.put(g.kind == RegionKind::Pointee ? numbers.of(static_cast<SymId>(g.key))
                                            : static_cast<std::uint64_t>(g.key));
      key.put(static_cast<std::uint64_t>(g.index));
    }
    key.put(0);
  }

  void value(const Value& v) {
    key.put(static_cast<std::uint64_t>(v.kind));
    key.put(static_cast<std::uint64_t>(v.flags));
    if (v.isSym())
      key.put(numbers.of(v.id));
    else if (v.kind == Value::Kind::Addr || v.kind == Value::Kind::Aggregate)
      region(v.id);
    else
      key.put(static_cast<std::uint64_t>(v.bits));
  }

  void facts(SymId s) {
    const Facts* f = st_.facts.find(s);
    if (!f) {
      key.put(0);
      return;
    }
    key.put(1 + static_cast<std::uint64_t>(f->nullness));
    key.put((f->range ? 1u : 0u) | (f->zeroAdmitted ? 2u : 0u) | (f->fromDeref ? 4u : 0u) |
            (f->openLow ? 8u : 0u) | (f->openHigh ? 16u : 0u) | (f->assumed ? 32u : 0u) |
            (f->seen ? 64u : 0u) | (f->vouched ? 128u : 0u) | (f->handed ? 256u : 0u) |
            (f->wraps ? 512u : 0u));
    if (f->seen) {
      key.put(static_cast<std::uint64_t>(f->seen->lo));
      key.put(static_cast<std::uint64_t>(f->seen->hi));
    }
    if (f->range) {
      key.put(static_cast<std::uint64_t>(f->range->lo));
      key.put(static_cast<std::uint64_t>(f->range->hi));
    }
    key.put(f->excluded.size());
    for (long long x : f->excluded)
      key.put(static_cast<std::uint64_t>(x));
  }

  void taint(const Taint& t) {
    key.put(t.flags + 1u);
    key.put(t.maxLength);
    key.put(static_cast<std::uint64_t>(t.source ? t.source->id : 0) + 1);
    region(t.from);
    key.put(t.alias ? numbers.of(t.alias) + 1 : 0);
  }

  void object(const Object& o) {
    key.put(static_cast<std::uint64_t>(o.status) * 2 + (o.escaped ? 1 : 0));
    if (o.size) {
      value(o.size->first);
      value(o.size->second);
    }
  }

  Key key;
  Numbering numbers;

 private:
  const Universe& u_;
  const State& st_;
};

} // namespace

/// A description of the state that does not depend on symbol numbering.
std::string Engine::fingerprint(const State& st) const {
  Describer d(u_, st);

  // Memory with a stable name first; pointees follow the symbols naming them.
  std::unordered_map<SymId, std::vector<std::pair<RegionId, Value>>> pointees;
  for (const auto& [r, v] : st.store) {
    const Region& root = u_.get(u_.rootOf(r));
    if (root.kind == RegionKind::Pointee) {
      pointees[static_cast<SymId>(root.key)].emplace_back(r, v);
    } else {
      d.key.put(r);
      d.value(v);
    }
  }
  for (size_t i = 0; i < d.numbers.order.size(); ++i) {
    const SymId s = d.numbers.order[i];
    const SymInfo& info = u_.sym(s);
    d.facts(s);
    if (const Taint* t = st.taint.values.find(s))
      d.taint(*t);
    if (info.region) {
      if (const Taint* t = st.taint.text.find(info.region))
        d.taint(*t);
    }
    d.key.put(info.mayBeNull ? static_cast<std::uint64_t>(info.source->id) + 1 : 0);
    d.key.put(info.origin && info.origin != s ? 1 + d.numbers.of(info.origin) : 0);
    d.key.put(info.args.size());
    if (!info.args.empty()) {
      d.key.bytes += info.op;
      for (const Value& a : info.args)
        d.value(a);
    }
    if (info.region) {
      if (u_.rootKind(info.region) == RegionKind::Heap)
        d.region(info.region);
      if (const Object* o = st.objects.find(u_.rootOf(info.region)))
        d.object(*o);
    }
    const auto it = pointees.find(s);
    if (it == pointees.end())
      continue;
    for (const auto& [r, v] : it->second) {
      d.region(r);
      d.value(v);
    }
  }

  d.key.bytes += '|';
  for (const auto& [r, o] : st.objects) {
    if (u_.get(r).kind != RegionKind::Pointee) {
      d.key.put(r);
      d.object(o);
    }
  }
  for (const auto& [s, f] : st.facts) {
    if (d.numbers.index.count(s))
      continue;
    const SymInfo& info = u_.sym(s);
    d.key.bytes += info.op;
    for (const Value& a : info.args)
      d.value(a);
    d.facts(s);
  }
  for (const auto& [node, old] : st.lost) {
    d.key.put(static_cast<std::uint64_t>(node->id));
    d.region(old);
  }
  d.key.bytes += '|';
  for (const auto& [r, t] : st.taint.text) {
    if (r && u_.get(u_.rootOf(r)).kind == RegionKind::Pointee)
      continue; // described with the symbol that names it
    d.key.put(r);
    d.taint(t);
  }
  for (const auto& [s, t] : st.taint.values) {
    if (d.numbers.index.count(s))
      continue;
    const SymInfo& info = u_.sym(s);
    d.key.bytes += info.op;
    for (const Value& a : info.args)
      d.value(a);
    d.taint(t);
  }
  d.key.bytes += '|';
  for (const Relation& r : st.relations) {
    d.key.put(static_cast<std::uint64_t>(r.op) * 2 + (r.truth ? 1 : 0));
    d.value(r.a);
    d.value(r.b);
  }
  d.key.bytes += '|';
  for (const auto& [r, text] : st.strings) {
    d.region(r);
    d.key.put(static_cast<std::uint64_t>(text.width));
    d.key.put(static_cast<std::uint64_t>(text.nonzero));
    d.key.put(text.end ? static_cast<std::uint64_t>(*text.end) + 1 : 0);
    d.key.put((text.restUnset ? 1u : 0u) | (text.limit ? 2u : 0u));
    d.value(text.length);
  }
  d.key.bytes += '|';
  for (RegionId r : st.uninit)
    d.region(r);
  d.key.bytes += '|';
  d.key.put(st.doubtful);
  for (const auto& [id, value] : st.tested)
    d.key.put(static_cast<std::uint64_t>(id) * 2 + value);
  d.key.bytes += '|';
  for (int decl : st.fresh)
    d.key.put(static_cast<std::uint64_t>(decl));
  d.key.bytes += '|';
  for (const auto& [block, loop] : st.loops) {
    d.key.put(block);
    d.key.put(static_cast<std::uint64_t>(loop.count) * 2 + loop.widened);
  }
  for (const auto& [site, count] : st.allocations) {
    d.key.put(static_cast<std::uint64_t>(site->id));
    d.key.put(static_cast<std::uint64_t>(count));
  }
  for (const auto& [s, p] : st.reallocs) {
    d.key.put(d.numbers.of(s));
    d.region(p.old);
  }
  return std::move(d.key.bytes);
}

void Engine::exitPath(State st, ExitKind kind, const ir::Node* node, const Value& value) {
  if (frame_->depth > 0) {
    if (kind != ExitKind::Throw) // a handler sees the state before the call
      leaveCallee(std::move(st), value, node);
    return;
  }
  if (kind == ExitKind::Return)
    uncheckedStores(st, node, value);
  const std::vector<RegionId> reported = lostByRealloc(st, kind, node);
  for (const auto& [region, object] : st.objects) {
    if (u_.get(region).kind == RegionKind::Heap && object.status == Object::Status::Allocated &&
        !object.escaped && object.family != Family::Stack && !contains(reported, region))
      emit(st, &Hooks::onLeak, LeakEvent{region, object, kind, node});
  }
  if (options_.keepExitStates)
    result_.exits.push_back(std::move(st));
}

namespace {

/// Some `return` of the function says something else than `success`: it has a
/// way to tell its caller that it failed.
bool canSayFailed(const ir::Node& n, bool pointer, bool negative = false) {
  if (n.kind == ir::Node::Kind::Return && !n.kids.empty() && n.kids.front()) {
    const ir::Node& v = *n.kids.front();
    const ir::Node* s = strip(&v);
    const bool zero = ir::isNullConstant(&v) ||
                      (s && s->kind == ir::Node::Kind::IntegerLiteral && s->intValue == 0);
    if (negative) // an error code: `-1`, `-ENOMEM`
      return s && s->kind == ir::Node::Kind::Unary && s->opSpelling == "-";
    return pointer ? zero : !zero;
  }
  for (const ir::Node* k : n.kids) {
    if (k && canSayFailed(*k, pointer, negative))
      return true;
  }
  return false;
}

} // namespace

void Engine::uncheckedStores(const State& st, const ir::Node* node, const Value& value) {
  const ir::Type* type = fn_.type ? fn_.type->returnType : nullptr;
  if (!type)
    return;
  const bool pointer = isPointerType(type);
  // Success: a pointer that is not null, or 0 of a status. Where errors are
  // negative, also a count (`return size;`) that no function call gave.
  if (type->canonicalKind == ir::Type::Kind::Bool)
    return;
  bool success = false;
  if (pointer) {
    success = nullness(st, value) == Nullness::NonNull;
  } else if (const auto t = midend::intTypeOf(type)) {
    if (value.kind == Value::Kind::Int) {
      success = value.bits == 0;
    } else if (t->isSigned && value.isSym() && !fromCall(value, 0) &&
               canSayFailed(fn_, false, true)) {
      const auto r = knownRange(st, value);
      success = !r || r->lo >= 0;
    }
  }
  if (!success)
    return;
  std::optional<bool> fails;
  for (const auto& [region, v] : st.store) {
    if (!v.isSym())
      continue;
    const SymInfo& info = u_.sym(v.id);
    if (info.op != "alloc" || info.origin != v.id || !info.mayBeNull || !info.source ||
        nullness(st, v) != Nullness::Unknown)
      continue;
    const RegionKind root = u_.rootKind(region);
    const Region& at = u_.get(region);
    const bool callers = root == RegionKind::Pointee || root == RegionKind::This;
    if (!callers || (at.kind != RegionKind::Field && at.kind != RegionKind::Pointee))
      continue;
    const Facts* f = st.facts.find(v.id);
    if (f && (f->handed || f->vouched))
      continue;
    if (!fails)
      fails = canSayFailed(fn_, pointer);
    if (!*fails)
      return;
    const auto name = at.kind == RegionKind::Field ? fields_.find(at.key) : fields_.end();
    emit(st, &Hooks::onUncheckedStore,
         UncheckedStoreEvent{node, info.source, name == fields_.end() ? "" : name->second});
  }
}

std::vector<RegionId> Engine::lostByRealloc(const State& st, ExitKind kind, const ir::Node* node) {
  std::vector<std::pair<const ir::Node*, RegionId>> candidates = st.lost;
  // Never checked: a block allocated here is taken to be used as if it could
  // not fail; a field or global keeps the null for others to see.
  for (const auto& [s, p] : st.reallocs) {
    if (p.overwrote && u_.rootKind(p.old) != RegionKind::Heap)
      candidates.emplace_back(p.overwrote, p.old);
  }
  std::vector<RegionId> reported;
  for (const auto& [at, old] : candidates) {
    const Object* found = st.objects.find(old);
    const Object object = found ? *found : Object{};
    // An unchecked reallocation is still pending: the old block reads as freed.
    const bool pending = std::any_of(st.reallocs.begin(), st.reallocs.end(),
                                     [&](const auto& item) { return item.second.old == old; });
    if ((object.status == Object::Status::Freed && !pending) || object.escaped)
      continue;
    const bool held = std::any_of(st.store.begin(), st.store.end(), [&](const auto& item) {
      const Value& v = item.second;
      const RegionId to = v.kind == Value::Kind::Addr ? v.id : v.isSym() ? u_.sym(v.id).region : 0;
      return to && u_.rootOf(to) == old && u_.rootOf(item.first) != old;
    });
    if (held)
      continue;
    LeakEvent e{old, object, kind, node};
    e.reallocation = at;
    emit(st, &Hooks::onLeak, e);
    reported.push_back(old);
  }
  return reported;
}

void Engine::lostObjects(const State& st, const ir::Node* at) {
  std::unordered_map<RegionId, std::vector<RegionId>> refers;
  std::vector<RegionId> todo;
  std::unordered_set<RegionId> reached;
  for (const auto& [region, value] : st.store) {
    const RegionId from = u_.rootOf(region);
    const RegionId to = value.kind == Value::Kind::Addr ? value.id
                        : value.isSym()                 ? u_.sym(value.id).region
                                                        : 0;
    if (!to)
      continue;
    const RegionKind kind = u_.rootKind(from);
    if (kind == RegionKind::Heap || kind == RegionKind::Pointee)
      refers[from].push_back(u_.rootOf(to));
    else if (reached.insert(u_.rootOf(to)).second)
      todo.push_back(u_.rootOf(to));
  }
  while (!todo.empty()) {
    const RegionId r = todo.back();
    todo.pop_back();
    for (RegionId next : refers[r]) {
      if (reached.insert(next).second)
        todo.push_back(next);
    }
  }
  for (const auto& [region, object] : st.objects) {
    if (u_.get(region).kind == RegionKind::Heap && object.status == Object::Status::Allocated &&
        !object.escaped && object.family != Family::Stack && !reached.count(region))
      emit(st, &Hooks::onLeak, LeakEvent{region, object, ExitKind::Crash, at});
  }
}

// ---------------------------------------------------------------------------
// Conditions that went one way only
// ---------------------------------------------------------------------------

namespace {

/// First variable or member the expression reads.
const ir::Node* subjectOf(const ir::Node* n) {
  n = strip(n);
  if (!n)
    return nullptr;
  if (n->kind == K::MemberRef)
    return n;
  if (n->kind == K::DeclRef)
    return n->type && n->type->canonicalKind != ir::Type::Kind::Function &&
                   n->type->canonicalKind != ir::Type::Kind::Enum
               ? n
               : nullptr;
  if (n->kind == K::Var)
    return n;
  if (n->kind == K::SizeOf)
    return nullptr;
  for (const ir::Node* k : n->kids) {
    if (const ir::Node* s = subjectOf(k))
      return s;
  }
  return nullptr;
}

bool isNullTest(const ir::Node* n) {
  n = strip(n);
  if (!n)
    return false;
  if (n->kind == K::DeclRef)
    return true;
  if (n->kind == K::Unary && n->opSpelling == "!" && !n->kids.empty())
    return strip(n->kids.front())->kind == K::DeclRef;
  if (n->kind != K::Binary || (n->opSpelling != "==" && n->opSpelling != "!=") ||
      n->kids.size() != 2)
    return false;
  for (int i = 0; i < 2; ++i) {
    if (strip(n->kids[i])->kind == K::DeclRef && ir::isNullConstant(n->kids[1 - i]))
      return true;
  }
  return false;
}

/// `&&` or `||` with a constant operand: code switched off or on by whoever
/// configured the build, not a mistake about values.
bool switchedByConstant(const ir::Node* n) {
  n = strip(n);
  if (!n)
    return false;
  if (n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||")) {
    for (const ir::Node* k : n->kids) {
      const ir::Node* operand = strip(k);
      while (operand && operand->kind == K::Unary && operand->opSpelling == "!" &&
             !operand->kids.empty())
        operand = strip(operand->kids.front());
      if (operand && operand->kind == K::IntegerLiteral)
        return true;
    }
  }
  return std::any_of(n->kids.begin(), n->kids.end(), switchedByConstant);
}

} // namespace

void Engine::logCondition(const State& before, const ir::Node* cond, const ir::Node* stmt,
                          const Conds& outs) {
  if (outs.empty())
    return;
  ConditionLog& log = conditions_[cond];
  for (const CondOut& c : outs)
    (c.truth ? log.sawTrue : log.sawFalse) = true;

  const ir::Node* subject = subjectOf(cond);
  if (!subject || subject->declId < 0)
    return;
  // What was known about the subject before the condition ran.
  RegionId where = 0;
  const auto variable = [&](int decl) { // conditions of the root function only
    return u_.region(locals_.count(decl) ? RegionKind::Local : RegionKind::Global, 0, decl);
  };
  if (subject->kind != K::MemberRef) {
    where = variable(subject->declId);
  } else if (!subject->kids.empty()) {
    const ir::Node* base = strip(subject->kids.front());
    if (base && base->kind == K::DeclRef && base->declId >= 0) {
      RegionId object = variable(base->declId);
      if (isPointerType(typeOf(subject->kids.front()))) {
        const Value* p = before.store.find(object);
        object = !p                             ? 0
                 : p->kind == Value::Kind::Addr ? p->id
                 : p->isSym()                   ? u_.sym(p->id).region
                                                : 0;
      }
      if (object)
        where = u_.region(RegionKind::Field, object, subject->declId);
    }
  }
  const Value* v = where ? before.store.find(where) : nullptr;
  const Facts* f = v && v->isSym() ? before.facts.find(v->id) : nullptr;
  const bool fresh = subject->kind == K::DeclRef && contains(before.fresh, subject->declId);
  const bool fromDeref = f && f->fromDeref;
  bool fromLength = measuresString(*cond);
  if (v && measured_.count(subject->declId))
    if (const auto r = range(before, *v); r && r->lo == r->hi)
      fromLength = true;
  if (!log.seen) {
    log.seen = true;
    ConditionSummary& s = log.summary;
    s.node = cond;
    s.stmt = stmt;
    s.subject = exprText(subject);
    s.inMacro = fromMacro(stmt);
    declRefs(cond, s.decls);
    s.pointerSubject = isPointerType(typeOf(subject));
    s.nullTest = isNullTest(cond);
    if (v) {
      s.nullness = nullness(before, *v);
      if (const auto r = range(before, *v))
        s.rangeText = r->toString();
    } else if (const auto t = midend::intTypeOf(typeOf(subject))) {
      s.rangeText = midend::typeRange(*t).toString();
    }
    log.event = before.lastEvent;
  }
  log.fresh = log.fresh && fresh;
  log.summary.fromDeref = log.summary.fromDeref || fromDeref;
  log.summary.fromLength = log.summary.fromLength || fromLength;
}

bool Engine::decidedLocally(const ir::Node* cond, bool outcome) {
  const auto at = std::find_if(cfg_.blocks.begin(), cfg_.blocks.end(),
                               [&](const CfgBlock& b) { return b.cond == cond; });
  if (at == cfg_.blocks.end() || !frame_ || switchedByConstant(cond))
    return false;
  std::vector<std::vector<unsigned>> preds(cfg_.blocks.size());
  for (const CfgBlock& b : cfg_.blocks) {
    for (const CfgEdge& e : b.succs)
      preds[e.target].push_back(b.id);
  }
  std::vector<unsigned> chain{at->id};
  while (preds[chain.back()].size() == 1 && chain.size() < 8 &&
         !contains(chain, preds[chain.back()].front()))
    chain.push_back(preds[chain.back()].front());

  Program* const program = options_.program;
  options_.program = nullptr; // a call is code that may do anything
  quiet_ = true;
  std::vector<State> states(1);
  for (auto b = chain.rbegin(); b != chain.rend(); ++b) {
    for (const ir::Node* s : cfg_.blocks[*b].stmts) {
      std::vector<State> next;
      for (State& st : states) {
        std::vector<State> after = exec(*frame_, std::move(st), s);
        next.insert(next.end(), std::make_move_iterator(after.begin()),
                    std::make_move_iterator(after.end()));
      }
      states = std::move(next);
      if (states.size() > 8)
        states.clear();
    }
  }
  bool decided = !states.empty();
  for (State& st : states) {
    Conds outs = condition(std::move(st), cond, at->branch);
    unlinked(outs, at->branch);
    decided = decided && !outs.empty() && std::all_of(outs.begin(), outs.end(), [&](const auto& c) {
                return c.truth == outcome;
              });
  }
  quiet_ = false;
  options_.program = program;
  return decided;
}

void Engine::finishConditions() {
  if (options_.incomplete)
    return; // "on every path" cannot be claimed
  std::vector<std::pair<int, ConditionLog*>> ordered;
  for (auto& [node, log] : conditions_) {
    // Of a function explored in part, only what does not rest on the paths.
    if (log.seen && log.sawTrue != log.sawFalse &&
        (!truncated_ || decidedLocally(node, log.sawTrue)))
      ordered.emplace_back(node->id, &log);
  }
  std::sort(ordered.begin(), ordered.end(),
            [](const auto& a, const auto& b) { return a.first < b.first; });
  for (auto& [id, log] : ordered) {
    log->summary.outcome = log->sawTrue;
    log->summary.freshAssignment = log->fresh;
    State st;
    st.lastEvent = log->event;
    emit(st, &Hooks::onCondition, log->summary);
  }
}

RunResult Engine::run() {
  collectDeclarations(fn_);
  Frame f;
  f.cfg = &cfg_;
  f.fn = &fn_;
  f.shape = &shapeOf(cfg_);
  f.self = u_.region(RegionKind::This, 0, 0);
  f.own = &own_[&fn_];
  f.stepLimit = options_.limits.inlineSteps;
  frame_ = &f;
  State entry;
  taintEntry(entry);
  declareSkippable(entry, fn_);
  explore(f, {std::move(entry)});
  inCondition_ = true;
  finishConditions();
  inCondition_ = false;
  result_.truncated = truncated_;
  result_.conditionsSettled =
      std::all_of(cfg_.blocks.begin(), cfg_.blocks.end(), [&](const CfgBlock& b) {
        if (!b.cond || !b.branch || b.branch->kind != K::If)
          return true;
        const auto log = conditions_.find(b.cond);
        return log != conditions_.end() && log->second.sawTrue && log->second.sawFalse;
      });
  result_.universe = universe_;
  for (const auto& [decl, node] : decls_)
    result_.variables.emplace(names_[decl], decl);
  result_.names = names_;
  result_.names.insert(fields_.begin(), fields_.end());
  result_.tokens = tokens_;
  return std::move(result_);
}

RunResult run(const midend::Cfg& cfg, const ir::Node& fn, const std::vector<Hooks*>& hooks,
              const RunOptions& options) {
  Engine engine(cfg, fn, hooks, options);
  return engine.run();
}

} // namespace kagami::engine
