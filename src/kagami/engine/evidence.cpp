// src/kagami/engine/evidence.cpp — what a path does not show (T-97b).
//
// Each rule here names a way a value or a branch can look like evidence on a
// path without being it: the test of a macro's author, a condition taken both
// ways with nothing written in between, a loop that did not run, the unlinking
// of a list element.

#include "engine/engine_impl.h"

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

void visit(const ir::Node& n, const std::function<void(const ir::Node&)>& f) {
  f(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      visit(*k, f);
  }
}

/// Without casts and wrappers.
const ir::Node* bare(const ir::Node* n) {
  n = strip(n);
  while (n && n->kind == K::Cast && !n->kids.empty())
    n = strip(n->kids.back());
  return n;
}

bool isWrite(const ir::Node& n) {
  return !n.kids.empty() &&
         ((n.kind == K::Binary && isAssignOp(n.opSpelling)) ||
          (n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--")));
}

bool isZero(const ir::Node* n) {
  if (!n)
    return false;
  if (ir::isNullConstant(n))
    return true;
  const ir::Node* s = bare(n);
  return s && s->kind == K::IntegerLiteral && s->intValue && *s->intValue == 0;
}

/// The pointer `p` of `p->f`, `p->s.f`.
const ir::Node* dereferenced(const ir::Node* n) {
  for (n = bare(n); n && n->kind == K::MemberRef && !n->kids.empty();) {
    const ir::Node* base = n->kids.front();
    if (isPointerType(typeOf(base)))
      return bare(base);
    n = bare(base);
  }
  return nullptr;
}

/// `X`, also when written `*(T*)&X`.
const ir::Node* written(const ir::Node* n) {
  n = strip(n);
  if (!n || n->kind != K::Unary || n->opSpelling != "*" || n->kids.empty())
    return n;
  const ir::Node* address = bare(n->kids.front());
  if (address && address->kind == K::Unary && address->opSpelling == "&" && !address->kids.empty())
    return strip(address->kids.front());
  return n;
}

} // namespace

bool Engine::fromMacro(const ir::Node* n) const {
  return n && options_.tu &&
         options_.tu->macroSpellings.count(std::make_tuple(n->loc.file, n->loc.line, n->loc.col));
}

/// A bound a macro's test gives still bounds: only the null or zero it
/// suggests is no evidence.
void Engine::onlyAssumed(Conds& outs, const State& before) const {
  for (CondOut& c : outs) {
    std::vector<SymId> learned, admitted;
    for (const auto& [s, facts] : c.state.facts) {
      const Facts* was = before.facts.find(s);
      const bool null =
          facts.nullness == Nullness::Null && (!was || was->nullness != Nullness::Null);
      const bool zero = facts.range && facts.range->lo == 0 && facts.range->hi == 0 &&
                        (!was || !was->range || !(*was->range == *facts.range));
      if (null || zero)
        learned.push_back(s);
      if (facts.zeroAdmitted && !(was && was->zeroAdmitted))
        admitted.push_back(s);
    }
    for (const SymId s : learned) {
      const Facts* was = before.facts.find(s);
      Facts& facts = c.state.facts[s];
      if (!facts.assumed)
        facts.seen = was ? was->range : std::nullopt;
      facts.assumed = true;
    }
    for (const SymId s : admitted)
      c.state.facts[s].zeroAdmitted = false;
  }
}

// ---------------------------------------------------------------------------
// Conditions taken twice
// ---------------------------------------------------------------------------

void Engine::watchConditions(const ir::Node& fn) {
  struct Seen {
    const ir::Node* stmt;
    bool negated;
  };
  std::map<std::string, std::pair<Watched, std::vector<Seen>>> found;
  visit(fn, [&](const ir::Node& n) {
    if (n.kind != K::If)
      return;
    size_t at = n.stringValue == "i" ? 1 : 0;
    while (at < n.kids.size() && n.kids[at] &&
           (n.kids[at]->kind == K::DeclStmt || n.kids[at]->kind == K::Var))
      ++at;
    if (at >= n.kids.size())
      return;
    bool negated = false;
    const ir::Node* cond = bare(n.kids[at]);
    for (;;) {
      if (cond && cond->kind == K::Unary && cond->opSpelling == "!" && !cond->kids.empty()) {
        cond = bare(cond->kids.front());
        negated = !negated;
      } else if (cond && cond->kind == K::Binary && cond->kids.size() == 2 &&
                 (cond->opSpelling == "==" || cond->opSpelling == "!=") &&
                 (isZero(cond->kids[0]) || isZero(cond->kids[1]))) {
        negated = negated != (cond->opSpelling == "==");
        cond = bare(cond->kids[isZero(cond->kids[0]) ? 1 : 0]);
      } else {
        break;
      }
    }
    // The text of the condition, by declaration and value rather than name.
    Watched reads;
    std::string text;
    bool memory = false; // more than local variables, which paths know exactly
    const std::function<bool(const ir::Node*)> describe = [&](const ir::Node* e) {
      e = bare(e);
      if (!e)
        return false;
      if (e->intValue) {
        text += "#" + std::to_string(*e->intValue);
        return true;
      }
      if (e->kind == K::DeclRef) {
        if (const ir::Node* d = options_.tu && options_.tu->arena && e->refId >= 0
                                    ? options_.tu->arena->node(e->refId)
                                    : nullptr;
            d && d->kind == K::EnumConstant && d->intValue) {
          text += "#" + std::to_string(*d->intValue);
          return true;
        }
        if (e->declId < 0)
          return false;
        text += "d" + std::to_string(e->declId);
        reads.decls.insert(e->declId);
        memory = memory || !locals_.count(e->declId);
        return true;
      }
      if (e->kind == K::SizeOf && e->sizeValue) {
        text += "#" + std::to_string(*e->sizeValue);
        return true;
      }
      const bool operation =
          (e->kind == K::Binary && !isAssignOp(e->opSpelling) && e->opSpelling != ",") ||
          (e->kind == K::Unary && e->opSpelling != "++" && e->opSpelling != "--" &&
           e->opSpelling != "&") ||
          e->kind == K::ArraySubscript || e->kind == K::MemberRef;
      if (!operation)
        return false;
      if (e->kind == K::MemberRef) {
        if (e->declId < 0)
          return false;
        reads.members.insert(e->declId);
        text += "m" + std::to_string(e->declId);
      }
      memory =
          memory || e->kind == K::MemberRef || e->kind == K::ArraySubscript || e->opSpelling == "*";
      text += e->opSpelling + "(";
      for (const ir::Node* k : e->kids) {
        if (!describe(k))
          return false;
        text += ",";
      }
      text += ")";
      return true;
    };
    if (!describe(cond) || !memory)
      return;
    auto& entry = found[text];
    entry.first = std::move(reads);
    entry.second.push_back({&n, negated});
  });
  for (auto& [text, entry] : found) {
    if (entry.second.size() < 2)
      continue;
    const auto [it, added] = watchedKeys_.emplace(text, static_cast<int>(watched_.size()));
    if (added)
      watched_.push_back(entry.first);
    for (const Seen& s : entry.second)
      watchedIfs_[s.stmt] = {it->second, s.negated};
  }
}

void Engine::noteOutcome(State& st, const ir::Node* stmt, bool truth) const {
  const auto it = watchedIfs_.find(stmt);
  if (it == watchedIfs_.end())
    return;
  const bool value = truth != it->second.negated;
  if (const bool* before = st.tested.find(it->second.id))
    st.doubtful = st.doubtful || *before != value;
  else
    st.tested[it->second.id] = value;
}

void Engine::forgetOutcomes(State& st, int decl, int member) const {
  if (st.tested.empty())
    return;
  st.tested.eraseIf([&](const auto& item) {
    const Watched& w = watched_[item.first];
    return (decl >= 0 && w.decls.count(decl)) || (member >= 0 && w.members.count(member));
  });
}

// ---------------------------------------------------------------------------
// Unlinking
// ---------------------------------------------------------------------------

void Engine::unlinked(Conds& outs, const ir::Node* stmt) {
  if (!stmt || stmt->kind != K::If || outs.empty())
    return;
  size_t at = stmt->stringValue == "i" ? 1 : 0;
  while (at < stmt->kids.size() && stmt->kids[at] &&
         (stmt->kids[at]->kind == K::DeclStmt || stmt->kids[at]->kind == K::Var))
    ++at;
  if (at + 1 >= stmt->kids.size() || !stmt->kids[at])
    return;
  std::map<std::string, const ir::Node*> tested; // pointers whose members the condition reads
  visit(*stmt->kids[at], [&](const ir::Node& n) {
    if (const ir::Node* p = n.kind == K::MemberRef ? dereferenced(&n) : nullptr)
      tested.emplace(exprText(p), p);
  });
  if (tested.empty())
    return;
  for (size_t arm = 0; arm < 2 && at + 1 + arm < stmt->kids.size(); ++arm) {
    if (!stmt->kids[at + 1 + arm])
      continue;
    // `head = p->next` on this arm.
    std::vector<std::pair<const ir::Node*, const ir::Node*>> moves;
    visit(*stmt->kids[at + 1 + arm], [&](const ir::Node& n) {
      if (n.kind != K::Binary || n.opSpelling != "=" || n.kids.size() != 2)
        return;
      const ir::Node* from = dereferenced(n.kids[1]);
      const ir::Node* to = written(n.kids[0]);
      if (!from || !to || !isPointerType(typeOf(to)))
        return;
      const auto p = tested.find(exprText(from));
      if (p == tested.end())
        return;
      if (const ir::Node* owner = dereferenced(to); owner && exprText(owner) == p->first)
        return; // `p->next = p->next->next` changes the element itself
      moves.emplace_back(to, p->second);
    });
    for (const auto& [to, element] : moves) {
      for (CondOut& c : outs) {
        if (c.truth == (arm == 0))
          continue; // the arm that moves it
        const bool quiet = quiet_;
        quiet_ = true;
        Places heads = place(c.state, to, false);
        Places elements = place(c.state, element, false);
        quiet_ = quiet;
        if (heads.size() != 1 || elements.size() != 1)
          continue;
        const RegionId head = heads.front().place.region;
        const RegionId from = elements.front().place.region;
        const Value* h = head ? c.state.store.find(head) : nullptr;
        const Value* e = from ? c.state.store.find(from) : nullptr;
        if (!h || !e || !e->isSym() || h->kind != e->kind || h->id != e->id)
          continue;
        c.state.store[head] = fresh("(unlinked)", typeOf(to));
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Loops
// ---------------------------------------------------------------------------

/// How often the loop runs is not known. That it might not run at all says
/// nothing about the values its body sets, about the arrays and records it
/// fills, nor that the list it walks is empty.
void Engine::skipped(State& after, const State& before, const std::vector<const ir::Node*>& body,
                     const ir::Node* cond) {
  std::set<int> variables, members, read, through;
  for (const ir::Node* code : body) {
    visit(*code, [&](const ir::Node& n) {
      if (isWrite(n)) {
        for (const ir::Node* t = bare(n.kids.front()); t;) {
          if (t->kind == K::DeclRef) {
            variables.insert(t->declId);
            break;
          }
          if ((t->kind != K::MemberRef && t->kind != K::ArraySubscript) || t->kids.empty())
            break;
          if (t->kind == K::MemberRef)
            members.insert(t->declId);
          if (isPointerType(typeOf(t->kids.front()))) {
            if (const ir::Node* p = bare(t->kids.front()); p && p->kind == K::DeclRef)
              through.insert(p->declId);
            break; // what it points to is not the variable
          }
          t = bare(t->kids.front());
        }
        if (const ir::Node* t = bare(n.kids.front());
            t && t->kind == K::Unary && t->opSpelling == "*" && !t->kids.empty()) {
          const ir::Node* p = bare(t->kids.front());
          while (p && p->kind == K::Unary && !p->kids.empty()) // `*q++ = x`
            p = bare(p->kids.front());
          if (p && p->kind == K::DeclRef)
            through.insert(p->declId);
        }
      }
      // Given to a call to be filled: `f(&x)`, `f(buffer)`.
      if (n.kind == K::Unary && n.opSpelling == "&" && !n.kids.empty()) {
        if (const ir::Node* t = bare(n.kids.front()); t && t->kind == K::DeclRef)
          variables.insert(t->declId);
      }
      if (n.kind == K::Call) {
        for (size_t i = 1; i < n.kids.size(); ++i) {
          if (const ir::Node* t = bare(n.kids[i]);
              t && t->kind == K::DeclRef && isArrayType(t->type))
            variables.insert(t->declId);
        }
      }
    });
  }
  if (cond) {
    visit(*cond, [&](const ir::Node& n) {
      if (n.kind == K::DeclRef && n.declId >= 0)
        read.insert(n.declId);
    });
  }
  const auto local = [&](RegionId r) {
    const Region& root = u_.get(u_.rootOf(r));
    return root.kind == RegionKind::Local && variables.count(root.key) ? root.key : -1;
  };
  // A cursor found null on entry: the list may be empty, nothing shows it is.
  for (const auto& [region, v] : after.store) {
    if (!v.isSym() || local(region) < 0)
      continue;
    const Facts* now = after.facts.find(v.id);
    const Facts* was = before.facts.find(v.id);
    if (now && now->nullness == Nullness::Null && (!was || was->nullness != Nullness::Null))
      after.facts[v.id].assumed = true;
  }
  const auto set = [&](RegionId r) {
    if (const int decl = local(r); decl >= 0 && !read.count(decl))
      return true;
    for (; r; r = u_.get(r).parent) {
      const Region& g = u_.get(r);
      if (g.kind == RegionKind::Field && members.count(g.key))
        return true;
    }
    return false;
  };
  // Blocks filled through a pointer: the loop that counts is the loop that fills.
  for (const int decl : through) {
    const Value* v = after.store.find(u_.region(RegionKind::Local, 0, decl));
    const RegionId to = !v                             ? 0
                        : v->kind == Value::Kind::Addr ? v->id
                        : v->isSym()                   ? u_.sym(v->id).region
                                                       : 0;
    if (to)
      std::erase_if(after.uninit, [&](RegionId r) { return u_.rootOf(r) == u_.rootOf(to); });
  }
  std::vector<std::pair<RegionId, Value>> gone;
  for (const auto& [region, v] : after.store) {
    // A variable nothing but the loop sets stays "may never be written", and
    // a cursor that was not moved still points where it did.
    if (v.kind != Value::Kind::Uninit && v.kind != Value::Kind::Aggregate &&
        v.kind != Value::Kind::Addr && set(region))
      gone.emplace_back(region, v);
  }
  for (const auto& [region, v] : gone) {
    const RegionId to = v.isSym() ? u_.sym(v.id).region : 0;
    if (to && u_.rootKind(to) == RegionKind::Heap)
      escapeRegion(after, to); // losing track of a block is not a leak
    // Written by now, only not known: erasing would read a new block as unwritten.
    SymInfo unknown;
    unknown.op = "(after loop)";
    unknown.type = intTypeOfValue(v);
    unknown.pointer = isPointerValue(v);
    forgetStrings(after, region);
    after.store[region] = Value::sym(u_.newSym(std::move(unknown)));
  }
  std::erase_if(after.uninit, set);
}

std::set<int> Engine::flagsOf(const std::vector<const ir::Node*>& code) const {
  std::set<int> constant, other;
  const auto isConstant = [&](const ir::Node* e) {
    const ir::Node* s = bare(e);
    if (s && s->kind == K::Unary && s->opSpelling == "-" && !s->kids.empty())
      s = bare(s->kids.front());
    if (!s)
      return false;
    if (s->intValue || ir::isNullConstant(e))
      return true;
    const ir::Node* d = s->kind == K::DeclRef && options_.tu && options_.tu->arena && s->refId >= 0
                            ? options_.tu->arena->node(s->refId)
                            : nullptr;
    return d && d->kind == K::EnumConstant;
  };
  for (const ir::Node* n : code) {
    visit(*n, [&](const ir::Node& e) {
      if (e.kind == K::Var && e.declId >= 0)
        other.insert(e.declId);
      if (e.kind == K::Unary && e.opSpelling == "&" && !e.kids.empty()) {
        if (const ir::Node* t = strip(e.kids.front()); t && t->kind == K::DeclRef)
          other.insert(t->declId);
      }
      if (!isWrite(e))
        return;
      const ir::Node* t = strip(e.kids.front());
      if (!t || t->kind != K::DeclRef || t->declId < 0)
        return;
      (e.opSpelling == "=" && e.kids.size() == 2 && isConstant(e.kids[1]) ? constant : other)
          .insert(t->declId);
    });
  }
  for (const int decl : other)
    constant.erase(decl);
  return constant;
}

std::set<int> Engine::guardedCursors(const std::vector<const ir::Node*>& code) const {
  std::set<std::string> tested;
  std::map<int, std::vector<std::string>> sources;
  std::set<int> other;
  const std::function<void(const ir::Node*)> test = [&](const ir::Node* e) {
    e = bare(e);
    if (!e)
      return;
    if (e->kind == K::Binary && e->kids.size() == 2) {
      if (e->opSpelling == "&&") {
        test(e->kids[0]);
        test(e->kids[1]);
        return;
      }
      if ((e->opSpelling == "!=" || e->opSpelling == "==") &&
          (isZero(e->kids[0]) || isZero(e->kids[1]))) {
        test(e->kids[isZero(e->kids[0]) ? 1 : 0]);
        return;
      }
    }
    if (e->kind == K::Unary && e->opSpelling == "!" && !e->kids.empty()) {
      test(e->kids.front());
      return;
    }
    if (isPointerType(typeOf(e)))
      tested.insert(exprText(e));
  };
  for (const ir::Node* n : code) {
    test(n);
    visit(*n, [&](const ir::Node& e) {
      if (e.kind == K::If || e.kind == K::While || e.kind == K::For || e.kind == K::DoWhile) {
        for (const ir::Node* k : e.kids)
          test(k);
      }
      if (e.kind == K::Binary && e.opSpelling == "&&")
        test(&e);
      if (!isWrite(e))
        return;
      const ir::Node* t = strip(e.kids.front());
      if (!t || t->kind != K::DeclRef || t->declId < 0 || !isPointerType(t->type))
        return;
      // Arithmetic does not make a null pointer of one that is not.
      if (e.opSpelling == "++" || e.opSpelling == "--" || e.opSpelling == "+=" ||
          e.opSpelling == "-=")
        sources[t->declId];
      else if (e.opSpelling == "=" && e.kids.size() == 2 && dereferenced(e.kids[1]))
        sources[t->declId].push_back(exprText(bare(e.kids[1])));
      else
        other.insert(t->declId);
    });
  }
  std::set<int> out;
  for (const auto& [decl, from] : sources) {
    if (!other.count(decl) && std::all_of(from.begin(), from.end(), [&](const std::string& s) {
          return tested.count(s) != 0;
        }))
      out.insert(decl);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Switch
// ---------------------------------------------------------------------------

bool Engine::coversEnum(const midend::CfgBlock& b) {
  if (!options_.tu || !options_.tu->arena || !options_.tu->root)
    return false;
  const ir::Node* selector = b.cond;
  while (selector && !(selector->type && selector->type->canonicalKind == ir::Type::Kind::Enum) &&
         selector->kids.size() == 1)
    selector = selector->kids.front();
  if (!selector || !selector->type || selector->type->canonicalKind != ir::Type::Kind::Enum)
    return false;
  if (enumOf_.empty()) {
    visit(*options_.tu->root, [&](const ir::Node& n) {
      if (n.kind != K::Enum)
        return;
      for (const ir::Node* k : n.kids) {
        if (k && k->kind == K::EnumConstant)
          enumOf_[k] = &n;
      }
    });
  }
  const ir::Node* enumeration = nullptr;
  std::set<long long> cases;
  for (const midend::CfgEdge& e : b.succs) {
    if (e.kind != midend::EdgeKind::Case || !e.caseStmt || e.caseStmt->kids.empty())
      continue;
    if (!e.caseStmt->intValue)
      return false;
    cases.insert(*e.caseStmt->intValue);
    const ir::Node* label = bare(e.caseStmt->kids.front());
    if (label && label->kind == K::DeclRef && label->refId >= 0) {
      const auto it = enumOf_.find(options_.tu->arena->node(label->refId));
      if (it != enumOf_.end())
        enumeration = it->second;
    }
  }
  if (!enumeration)
    return false;
  return std::all_of(enumeration->kids.begin(), enumeration->kids.end(), [&](const ir::Node* k) {
    return !k || k->kind != K::EnumConstant || (k->intValue && cases.count(*k->intValue));
  });
}

} // namespace kagami::engine
