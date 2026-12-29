// src/kagami/checkers/switch_flow.cpp
//
// MISSING_BREAK. Falling through is legal and often meant, so it is reported
// only when nothing says it is (no `[[fallthrough]]`, attribute, macro or
// comment), and either
//  - the next case overwrites a value this one assigned (integrity 3), or
//  - it is the only such place in a switch whose other cases jump out
//    (integrity 2: likely, not proven).
//
// MISSING_DEFAULT. A switch without default is ordinary code. It is reported
// when the selector is `x % n`, some value of that range has no case, and the
// cases exist to set a variable that is read afterwards.

#include "checkers/switch_flow.h"

#include "midend/cfg.h"
#include "midend/reach.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace kagami::checkers {

namespace {

using flow::K;

struct Group {
  std::vector<const ir::Node*> labels; ///< Case / Default
  std::vector<const ir::Node*> stmts;
};

/// The cases of a switch body in order. Labels nested deeper (Duff) are not
/// listed; then `complete` is false.
std::vector<Group> groups(const ir::Node& sw) {
  std::vector<Group> out;
  if (sw.kids.empty() || !sw.kids.back() || sw.kids.back()->kind != K::Compound)
    return out;
  for (const ir::Node* child : sw.kids.back()->kids) {
    const ir::Node* n = child;
    while (n && (n->kind == K::Case || n->kind == K::Default)) {
      if (out.empty() || !out.back().stmts.empty())
        out.push_back({});
      out.back().labels.push_back(n);
      const size_t parts = n->kind == K::Default ? 1 : 2;
      n = n->kids.size() >= parts ? n->kids.back() : nullptr;
    }
    if (n && !out.empty() && n->kind != K::NullStmt)
      out.back().stmts.push_back(n);
  }
  return out;
}

bool onlyBreaks(const Group& g) {
  return std::all_of(g.stmts.begin(), g.stmts.end(),
                     [](const ir::Node* s) { return s->kind == K::Break; });
}

/// The source between two cases says the fall through is meant.
bool saysFallThrough(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  for (const char* word :
       {"fallthrough", "fall_through", "fallthru", "fall_thru", "[[fallthrough"}) {
    if (text.find(word) != std::string::npos)
      return true;
  }
  // Other wordings count in comments only.
  for (size_t at = 0; (at = text.find('/', at)) != std::string::npos; ++at) {
    size_t end = std::string::npos;
    if (text.compare(at, 2, "/*") == 0)
      end = text.find("*/", at + 2);
    else if (text.compare(at, 2, "//") == 0)
      end = text.find('\n', at);
    else
      continue;
    const std::string comment =
        text.substr(at, end == std::string::npos ? std::string::npos : end - at);
    for (const char* word : {"fall", "thru", "through", "no break", "nobreak", "no-break",
                             "deliberate", "intention", "continue", "also", "same as"}) {
      if (comment.find(word) != std::string::npos)
        return true;
    }
    if (end == std::string::npos)
      break;
    at = end;
  }
  return false;
}

const ir::Node* assignedVariable(const ir::Node& s) {
  const ir::Node* n = flow::strip(&s);
  if (!n || n->kind != K::Binary || n->opSpelling != "=" || n->kids.size() != 2 || !n->kids[0])
    return nullptr;
  const ir::Node* target = flow::strip(n->kids[0]);
  return target && target->kind == K::DeclRef && target->declId >= 0 ? target : nullptr;
}

bool mentions(const ir::Node& n, int declId) {
  return flow::any(n,
                   [&](const ir::Node& k) { return k.kind == K::DeclRef && k.declId == declId; });
}

/// The variable `from` assigns last and `to` assigns again before reading it.
const ir::Node* overwritten(const flow::Function& fn, const Group& from, const Group& to) {
  for (size_t i = from.stmts.size(); i-- > 0;) {
    const ir::Node* v = assignedVariable(*from.stmts[i]);
    if (!v || !fn.isPrivate(v->declId))
      continue;
    bool later = false;
    for (size_t j = i + 1; j < from.stmts.size(); ++j)
      later = later || mentions(*from.stmts[j], v->declId);
    if (later)
      continue;
    for (const ir::Node* s : to.stmts) {
      if (!mentions(*s, v->declId))
        continue;
      const ir::Node* again = assignedVariable(*s);
      if (again && again->declId == v->declId && !mentions(*flow::strip(s)->kids[1], v->declId))
        return v;
      break;
    }
  }
  return nullptr;
}

} // namespace

MissingBreakChecker::MissingBreakChecker()
    : FlowChecker("KGM-LOG-007", "MISSING_BREAK", "log", analysis::EngineKind::Dataflow, 3,
                  analysis::Impact::Medium) {}

void MissingBreakChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  std::vector<const ir::Node*> switches;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind == K::Switch)
      switches.push_back(&n);
  });
  if (switches.empty() || !fn.source())
    return;
  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn.node));
  if (!cfg || !cfg->notes.empty())
    return;
  const auto reach = midend::buildReachability(*cfg);

  for (const ir::Node* sw : switches) {
    if (fn.tu.macroSpellings.count(std::make_tuple(sw->loc.file, sw->loc.line, sw->loc.col)))
      continue;
    const std::vector<Group> cases = groups(*sw);
    // Block of each label of this switch.
    std::map<const ir::Node*, unsigned> blockOf;
    for (const midend::CfgBlock& b : cfg->blocks) {
      if (b.branch != sw)
        continue;
      for (const midend::CfgEdge& e : b.succs) {
        if (e.caseStmt)
          blockOf[e.caseStmt] = e.target;
      }
    }
    const auto fallsInto = [&](const ir::Node* label) {
      const auto it = blockOf.find(label);
      if (it == blockOf.end())
        return false;
      for (const midend::CfgBlock& b : cfg->blocks) {
        for (const midend::CfgEdge& e : b.succs) {
          if (e.target == it->second && e.cond == "fallthrough" && reach.reachable[b.id])
            return true;
        }
      }
      return false;
    };

    std::vector<size_t> falling; ///< groups that run on into the next one
    size_t leaving = 0;
    for (size_t i = 0; i + 1 < cases.size(); ++i) {
      if (cases[i].stmts.empty())
        continue;
      if (fallsInto(cases[i + 1].labels.front()))
        falling.push_back(i);
      else
        ++leaving;
    }
    size_t silent = 0; // fall-throughs nothing explains
    std::vector<size_t> unexplained;
    for (const size_t i : falling) {
      const ir::Node& next = *cases[i + 1].labels.front();
      const ir::Node& last = *cases[i].stmts.back();
      if (saysFallThrough(fn.between(last.loc.offset, next.loc.offset)) || onlyBreaks(cases[i + 1]))
        continue;
      ++silent;
      unexplained.push_back(i);
    }
    for (const size_t i : unexplained) {
      const ir::Node& next = *cases[i + 1].labels.front();
      const ir::Node* v = overwritten(fn, cases[i], cases[i + 1]);
      if (v) {
        out.push_back(defect(fn, next, 484,
                             "case falls through and the value of '" + v->name +
                                 "' set before is overwritten",
                             v->name, 3));
      } else if (silent == 1 && leaving >= 2) {
        out.push_back(defect(fn, next, 484,
                             "the previous case runs on into this one; the other cases of the "
                             "switch leave it",
                             "", 2));
      }
    }
  }
}

MissingDefaultChecker::MissingDefaultChecker()
    : FlowChecker("KGM-LOG-008", "MISSING_DEFAULT", "log", analysis::EngineKind::Dataflow, 2,
                  analysis::Impact::Low) {}

void MissingDefaultChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  // Compound statement → the switch statements directly in it.
  std::vector<std::pair<const ir::Node*, size_t>> switches;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind != K::Compound)
      return;
    for (size_t i = 0; i < n.kids.size(); ++i) {
      if (n.kids[i] && n.kids[i]->kind == K::Switch)
        switches.emplace_back(&n, i);
    }
  });

  for (const auto& [block, at] : switches) {
    const ir::Node& sw = *block->kids[at];
    if (sw.kids.size() < 2)
      continue;
    const std::vector<Group> cases = groups(sw);
    if (cases.empty())
      continue;
    std::set<long long> values;
    bool known = true;
    for (const Group& g : cases) {
      for (const ir::Node* l : g.labels) {
        // A default, or a GNU range `case a ... b`.
        if (l->kind == K::Default || !l->intValue || l->kids.size() > 2)
          known = false;
        else
          values.insert(*l->intValue);
      }
    }
    if (!known)
      continue;
    // Is there a default label deeper down?
    if (flow::any(*sw.kids.back(), [](const ir::Node& n) { return n.kind == K::Default; }))
      continue;

    // The selector: `e % n` itself or a variable just assigned so.
    const ir::Node* selector = flow::stripCasts(sw.kids[sw.kids.size() - 2]);
    if (!selector)
      continue;
    if (selector->kind == K::DeclRef && fn.isPrivate(selector->declId)) {
      const ir::Node* value = nullptr;
      for (size_t i = at; i-- > 0;) {
        const ir::Node* s = block->kids[i];
        if (!s || !mentions(*s, selector->declId)) {
          if (s && s->kind == K::DeclStmt) {
            for (const ir::Node* v : s->kids) {
              if (v && v->declId == selector->declId && !v->kids.empty())
                value = v->kids.back();
            }
            if (value)
              break;
          }
          continue;
        }
        const ir::Node* v = assignedVariable(*s);
        if (v && v->declId == selector->declId)
          value = flow::strip(s)->kids[1];
        break;
      }
      selector = flow::stripCasts(value);
    }
    if (!selector || selector->kind != K::Binary || selector->opSpelling != "%" ||
        selector->kids.size() != 2)
      continue;
    const auto modulus = fn.constant(selector->kids[1]);
    if (!modulus || *modulus < 2 || *modulus > 4096)
      continue;
    long long missing = -1;
    for (long long v = 0; v < *modulus && missing < 0; ++v) {
      if (!values.count(v))
        missing = v;
    }
    if (missing < 0)
      continue;

    // Every case sets the same variable, and it is read after the switch.
    std::set<int> common;
    std::map<int, std::string> names;
    bool first = true;
    for (const Group& g : cases) {
      std::set<int> set;
      for (const ir::Node* s : g.stmts) {
        if (const ir::Node* v = assignedVariable(*s)) {
          set.insert(v->declId);
          names[v->declId] = v->name;
        }
      }
      if (first) {
        common = std::move(set);
        first = false;
      } else {
        std::erase_if(common, [&](int d) { return !set.count(d); });
      }
    }
    for (const int declId : common) {
      bool read = false;
      for (size_t i = at + 1; i < block->kids.size() && !read; ++i) {
        const ir::Node* s = block->kids[i];
        if (!s || !mentions(*s, declId))
          continue;
        const ir::Node* v = assignedVariable(*s);
        read = !(v && v->declId == declId);
        break;
      }
      if (!read)
        continue;
      out.push_back(defect(fn, sw, 478,
                           "switch without default: " + std::to_string(missing) +
                               " is possible and leaves '" + names[declId] + "' as it was",
                           names[declId]));
      break;
    }
  }
}

} // namespace kagami::checkers
