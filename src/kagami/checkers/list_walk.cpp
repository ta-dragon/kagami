// src/kagami/checkers/list_walk.cpp
//
// Reported only when nothing else could end the walk before the null: the loop
// condition does not test the pointer or the link it follows, compares the
// pointer with nothing (a circular list or a sentinel), and the body only
// reads through it.

#include "checkers/list_walk.h"

#include "checkers/flow_util.h"

#include <algorithm>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using flow::K;

/// The variable `e` names, or -1.
int variable(const ir::Node* e) {
  e = flow::stripCasts(e);
  return e && e->kind == K::DeclRef ? e->declId : -1;
}

/// `p->f`: the declId of `p`, or -1.
int through(const ir::Node& e) {
  if (e.kind != K::MemberRef || e.kids.empty() || !e.kids.front())
    return -1;
  const ir::Node* base = flow::stripCasts(e.kids.front());
  return base && base->kind == K::DeclRef && base->type &&
                 base->type->canonicalKind == ir::Type::Kind::Pointer
             ? base->declId
             : -1;
}

bool isNull(const ir::Node* e) {
  const ir::Node* s = flow::stripCasts(e);
  return (e && ir::isNullConstant(e)) ||
         (s && (ir::isNullConstant(s) ||
                (s->kind == K::IntegerLiteral && s->intValue && *s->intValue == 0)));
}

/// The variables of which one being null makes `cond` true: `!p`, `p == 0`,
/// `!p || q`.
void nullWhenTrue(const ir::Node* cond, std::set<int>& out) {
  cond = flow::strip(cond);
  if (!cond)
    return;
  if (cond->kind == K::Unary && cond->opSpelling == "!" && !cond->kids.empty()) {
    if (const int p = variable(cond->kids.front()); p >= 0)
      out.insert(p);
  } else if (cond->kind == K::Binary && cond->kids.size() == 2) {
    if (cond->opSpelling == "||") {
      nullWhenTrue(cond->kids[0], out);
      nullWhenTrue(cond->kids[1], out);
    } else if (cond->opSpelling == "==") {
      for (int side = 0; side < 2; ++side) {
        if (const int p = variable(cond->kids[side]); p >= 0 && isNull(cond->kids[1 - side]))
          out.insert(p);
      }
    }
  }
}

/// `n` does not go on with the next statement.
bool leaves(const ir::Node* n) {
  n = flow::strip(n);
  if (!n)
    return false;
  if (n->kind == K::Compound)
    return !n->kids.empty() && leaves(n->kids.back());
  return n->kind == K::Return || n->kind == K::Goto || n->kind == K::Break ||
         n->kind == K::Continue;
}

/// Written, or its address taken.
bool changes(const ir::Node& n, int p) {
  return flow::any(n, [&](const ir::Node& k) {
    return (flow::isAssignment(k) || flow::isIncrement(k) ||
            (k.kind == K::Unary && k.opSpelling == "&")) &&
           !k.kids.empty() && variable(k.kids.front()) == p;
  });
}

/// `p = p->f`: the declId of the member, or -1.
int advances(const ir::Node* s, int& p) {
  s = flow::strip(s);
  if (!s || s->kind != K::Binary || s->opSpelling != "=" || s->kids.size() != 2)
    return -1;
  p = variable(s->kids[0]);
  const ir::Node* from = flow::stripCasts(s->kids[1]);
  return p >= 0 && from && through(*from) == p ? from->declId : -1;
}

struct Loop {
  const ir::Node* cond = nullptr;
  const ir::Node* inc = nullptr;
  const ir::Node* body = nullptr;
};

Loop partsOf(const ir::Node& n) {
  Loop l;
  const size_t size = n.kids.size();
  if (n.kind == K::While && size == 2) {
    l.cond = n.kids[0];
    l.body = n.kids[1];
  } else if (n.kind == K::DoWhile && size == 2) {
    l.body = n.kids[0];
    l.cond = n.kids[1];
  } else if (n.kind == K::For && size >= 1 && n.stringValue.size() == size - 1) {
    for (size_t i = 0; i + 1 < size; ++i) {
      if (n.stringValue[i] == 'c')
        l.cond = n.kids[i];
      else if (n.stringValue[i] != 'i')
        l.inc = n.kids[i];
    }
    l.body = n.kids.back();
  }
  return l;
}

/// Every mention of `p` in `n` reads a member through it, other than as the
/// link `link` (`advance` excepted, which is the step itself).
bool onlyReads(const ir::Node& n, int p, int link, const ir::Node* advance) {
  if (flow::strip(&n) == advance)
    return true;
  if (through(n) == p)
    return n.declId != link;
  if (n.kind == K::DeclRef && n.declId == p)
    return false;
  return std::all_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return !k || onlyReads(*k, p, link, advance); });
}

class ListWalk final : public flow::FlowChecker {
 public:
  ListWalk()
      : FlowChecker("KGM-NUL-001", "FORWARD_NULL", "null", analysis::EngineKind::Dataflow, 2,
                    analysis::Impact::High) {}

 protected:
  void check(const flow::Function& fn, std::vector<analysis::Defect>& out) override {
    statements(fn, *fn.body, {}, out);
  }

 private:
  /// `tested`: the pointers an earlier statement left the code for when null.
  void statements(const flow::Function& fn, const ir::Node& n, std::set<int> tested,
                  std::vector<analysis::Defect>& out) {
    if (n.kind != K::Compound) {
      if (n.kind == K::While || n.kind == K::DoWhile || n.kind == K::For)
        loop(fn, n, tested, out);
      for (const ir::Node* k : n.kids) {
        if (k)
          statements(fn, *k, tested, out);
      }
      return;
    }
    for (const ir::Node* k : n.kids) {
      if (!k)
        continue;
      statements(fn, *k, tested, out);
      for (auto it = tested.begin(); it != tested.end();)
        it = changes(*k, *it) ? tested.erase(it) : std::next(it);
      const ir::Node* s = flow::strip(k);
      if (s && s->kind == K::If && s->stringValue.empty() && s->kids.size() == 2 &&
          leaves(s->kids[1]))
        nullWhenTrue(s->kids[0], tested);
    }
  }

  void loop(const flow::Function& fn, const ir::Node& n, const std::set<int>& tested,
            std::vector<analysis::Defect>& out) {
    const Loop l = partsOf(n);
    if (!l.cond || !l.body || tested.empty() || !fn.isWritten(*l.cond))
      return;
    // The step, made on every iteration.
    std::vector<const ir::Node*> steps;
    if (l.inc)
      steps.push_back(l.inc);
    const ir::Node* body = flow::strip(l.body);
    if (body && body->kind == K::Compound)
      steps.insert(steps.end(), body->kids.begin(), body->kids.end());
    else if (body)
      steps.push_back(body);
    for (const ir::Node* s : steps) {
      int p = -1;
      const int link = advances(s, p);
      if (link < 0 || !tested.count(p))
        continue;
      const ir::Node* step = flow::strip(s);
      if (!onlyReads(*l.cond, p, link, step) || !onlyReads(*l.body, p, link, step) ||
          (l.inc && !onlyReads(*l.inc, p, link, step)))
        continue;
      const ir::Node* read = nullptr;
      flow::walk(*l.cond, [&](const ir::Node& k) {
        if (!read && through(k) == p)
          read = &k;
      });
      if (!read)
        continue;
      const std::string name = flow::stripCasts(read->kids.front())->name;
      out.push_back(defect(fn, *read, 476,
                           "'" + name +
                               "' was tested for null before the walk, and the next "
                               "element is read without the test",
                           name));
      return;
    }
  }
};

} // namespace

std::vector<analysis::AnalysisResult> listWalkDefects(const ir::TranslationUnit& tu,
                                                      analysis::AnalysisBudget& budget) {
  return ListWalk().analyzeTranslationUnit(tu, budget);
}

} // namespace kagami::checkers
