// src/kagami/checkers/data_bounds.cpp — T-96.

#include "checkers/data_bounds.h"

#include "checkers/flow_util.h"
#include "midend/int_type.h"

#include <algorithm>
#include <functional>
#include <map>

namespace kagami::checkers {

namespace {

using K = ir::Node::Kind;

bool isLoop(const ir::Node& n) {
  return n.kind == K::For || n.kind == K::While || n.kind == K::DoWhile || n.kind == K::ForRange;
}

void each(const ir::Node& n, const std::function<void(const ir::Node&)>& visit) {
  visit(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      each(*k, visit);
  }
}

bool any(const ir::Node& n, const std::function<bool(const ir::Node&)>& test) {
  if (test(n))
    return true;
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return k && any(*k, test); });
}

int variable(const ir::Node* n) {
  n = flow::stripCasts(n);
  return n && n->kind == K::DeclRef ? n->declId : -1;
}

bool isComparisonText(const std::string& op) {
  return op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=";
}

/// The variables a loop assigns, and how often.
std::map<int, int> written(const ir::Node& loop) {
  std::map<int, int> out;
  each(loop, [&](const ir::Node& n) {
    if (n.kind == K::Var && n.declId >= 0)
      out[n.declId] += 2;
    if (n.kids.empty())
      return;
    const bool step = n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--");
    const bool assign = n.kind == K::Binary && flow::isAssignment(n);
    const bool taken = n.kind == K::Unary && n.opSpelling == "&";
    if (step || assign || taken) {
      if (const int v = variable(n.kids[0]); v >= 0)
        out[v] += taken ? 2 : 1;
    }
  });
  return out;
}

/// What the loop tests to decide whether it goes on.
struct Exits {
  std::vector<const ir::Node*> conditions;
  bool unknown = false; ///< it can leave in a way not understood
};

bool leaves(const ir::Node& n) {
  return any(n, [](const ir::Node& k) {
    return k.kind == K::Break || k.kind == K::Return || k.kind == K::Goto;
  });
}

Exits exitsOf(const ir::Node& loop) {
  Exits out;
  const size_t size = loop.kids.size();
  const ir::Node* cond = nullptr;
  const ir::Node* body = nullptr;
  if (loop.kind == K::While && size == 2) {
    cond = loop.kids[0];
    body = loop.kids[1];
  } else if (loop.kind == K::DoWhile && size == 2) {
    body = loop.kids[0];
    cond = loop.kids[1];
  } else if (loop.kind == K::For && size >= 1) {
    const size_t parts = size - 1;
    std::string roles = loop.stringValue;
    if (roles.size() != parts)
      roles = parts == 3 ? "icn" : "";
    if (roles.size() != parts && parts) {
      out.unknown = true;
      return out;
    }
    for (size_t i = 0; i < parts; ++i) {
      if (roles[i] == 'c')
        cond = loop.kids[i];
    }
    body = loop.kids.back();
  }
  if (!body) {
    out.unknown = true;
    return out;
  }
  const ir::Node* value = flow::stripCasts(cond);
  if (value && !(value->kind == K::IntegerLiteral && value->intValue.value_or(0) != 0))
    out.conditions.push_back(cond);
  // An `if` around a jump out; a jump nothing tests is not understood.
  std::function<void(const ir::Node&, bool)> visit = [&](const ir::Node& n, bool tested) {
    if (isLoop(n) || n.kind == K::Switch) {
      out.unknown = true;
      return;
    }
    if (n.kind == K::Break || n.kind == K::Return || n.kind == K::Goto) {
      out.unknown = out.unknown || !tested;
      return;
    }
    if (n.kind == K::If && n.kids.size() >= 2 && n.kids[0]) {
      if (leaves(n))
        out.conditions.push_back(n.kids[0]);
      tested = true;
    }
    for (const ir::Node* k : n.kids) {
      if (k)
        visit(*k, tested);
    }
  };
  visit(*body, false);
  return out;
}

} // namespace

bool checkedOnlyAbove(const engine::Context& context, const engine::Value& v) {
  const engine::Facts* f = v.isSym() ? context.facts(v) : nullptr;
  if (!f || !f->wraps || !f->range)
    return false;
  const auto& type = context.universe().sym(v.id).type;
  if (!type)
    return false;
  const auto limits = midend::typeRange(*type);
  return f->range->lo == limits.lo && f->range->hi < limits.hi;
}

namespace {

std::set<const ir::Node*> writesUntilTheData(const ir::Node& function) {
  std::set<const ir::Node*> out;
  std::vector<const ir::Node*> loops;
  each(function, [&](const ir::Node& n) {
    if (n.kind == K::While || n.kind == K::For || n.kind == K::DoWhile)
      loops.push_back(&n);
  });
  for (const ir::Node* loop : loops) {
    const std::map<int, int> changed = written(*loop);
    const Exits exits = exitsOf(*loop);
    if (exits.unknown || exits.conditions.empty())
      continue;
    each(*loop, [&](const ir::Node& n) {
      // `s[i] = <data>` into an array of fixed size.
      if (n.kind != K::Binary || n.opSpelling != "=" || n.kids.size() != 2)
        return;
      const ir::Node* target = flow::stripCasts(n.kids[0]);
      if (!target || target->kind != K::ArraySubscript || target->kids.size() != 2)
        return;
      const ir::Node* array = flow::stripCasts(target->kids[0]);
      if (!array || !array->type || !array->type->arraySize || *array->type->arraySize < 2)
        return;
      const ir::Node* index = flow::stripCasts(target->kids[1]);
      if (index && index->kind == K::Unary && index->opSpelling == "++" && !index->kids.empty())
        index = flow::stripCasts(index->kids[0]);
      const int i = variable(index);
      const auto steps = changed.find(i);
      if (i < 0 || steps == changed.end() || steps->second != 1)
        return;
      // The value is read by a call, here or in the statement that fills `c`.
      const ir::Node* source = flow::stripCasts(n.kids[1]);
      const int c = variable(source);
      bool read = source && source->kind == K::Call;
      if (!read && c >= 0 && changed.count(c)) {
        read = any(*loop, [&](const ir::Node& k) {
          if (k.kind != K::Binary || k.opSpelling != "=" || k.kids.size() != 2 ||
              variable(k.kids[0]) != c)
            return false;
          const ir::Node* from = flow::stripCasts(k.kids[1]);
          return from && from->kind == K::Call;
        });
      }
      if (!read)
        return;
      // The element read back, or the variable it was taken from.
      const auto isData = [&](const ir::Node& k) {
        if (c >= 0 && k.kind == K::DeclRef && k.declId == c)
          return true;
        return k.kind == K::ArraySubscript && k.kids.size() == 2 &&
               textOf(k.kids[0]) == textOf(target->kids[0]) && variable(k.kids[1]) == i;
      };
      // Whether `k` mentions a variable the loop changes, apart from the data.
      std::function<bool(const ir::Node&)> moves = [&](const ir::Node& k) {
        if (isData(k))
          return false;
        if (k.kind == K::DeclRef && changed.count(k.declId) && k.declId != c)
          return true;
        return std::any_of(k.kids.begin(), k.kids.end(),
                           [&](const ir::Node* x) { return x && moves(*x); });
      };
      for (const ir::Node* test : exits.conditions) {
        if (moves(*test) || !any(*test, isData))
          return;
      }
      // Any other test of the counter limits it (`if (i < N)`, an assertion).
      std::function<bool(const ir::Node&)> mentions = [&](const ir::Node& k) {
        if (isData(k))
          return false;
        if (k.kind == K::DeclRef && k.declId == i)
          return true;
        return std::any_of(k.kids.begin(), k.kids.end(),
                           [&](const ir::Node* x) { return x && mentions(*x); });
      };
      const bool limited = any(*loop, [&](const ir::Node& k) {
        if (k.kind == K::Binary && isComparisonText(k.opSpelling))
          return mentions(k);
        if (k.kind == K::Conditional && !k.kids.empty())
          return mentions(*k.kids[0]);
        if (k.kind == K::If && !k.kids.empty())
          return mentions(*k.kids[0]);
        return false;
      });
      if (!limited)
        out.insert(target);
    });
  }
  return out;
}

/// The variable is compared with a constant next to `room`.
bool testedAgainst(const ir::Node& function, int decl, long long room) {
  return any(function, [&](const ir::Node& k) {
    if (k.kind != K::Binary || k.kids.size() != 2 || !isComparisonText(k.opSpelling) ||
        k.opSpelling == "==" || k.opSpelling == "!=")
      return false;
    for (int i = 0; i < 2; ++i) {
      const ir::Node* limit = flow::stripCasts(k.kids[1 - i]);
      if (variable(k.kids[i]) != decl || !limit)
        continue;
      const std::optional<long long> v = limit->kind == K::IntegerLiteral ? limit->intValue
                                         : limit->kind == K::SizeOf       ? limit->sizeValue
                                                                          : std::nullopt;
      if (v && *v >= room - 1 && *v <= room + 1)
        return true;
    }
    return false;
  });
}

/// The function compares the variable in a way that may well be its limit,
/// also where the path engine does not follow it. Asking whether it is more
/// than 0, and counting up to it, are not.
bool compared(const ir::Node& function, int decl) {
  const auto names = [&](const ir::Node& side) {
    return any(side, [&](const ir::Node& x) { return x.kind == K::DeclRef && x.declId == decl; });
  };
  std::set<const ir::Node*> counting; // `j < len` in the condition of a loop
  const std::function<void(const ir::Node&)> loops = [&](const ir::Node& n) {
    if (isLoop(n)) {
      for (const ir::Node* k : n.kids) {
        const ir::Node* c = flow::stripCasts(k);
        if (!c || c->kind != K::Binary || c->kids.size() != 2)
          continue;
        const bool less = c->opSpelling == "<" || c->opSpelling == "<=";
        const bool more = c->opSpelling == ">" || c->opSpelling == ">=";
        if ((less || more) && c->kids[less ? 1 : 0] && variable(c->kids[less ? 1 : 0]) == decl)
          counting.insert(c);
      }
    }
    for (const ir::Node* k : n.kids) {
      if (k)
        loops(*k);
    }
  };
  loops(function);
  return any(function, [&](const ir::Node& k) {
    if (k.kind != K::Binary || k.kids.size() != 2 || !isComparisonText(k.opSpelling) ||
        counting.count(&k))
      return false;
    for (int i = 0; i < 2; ++i) {
      if (!k.kids[i] || !k.kids[1 - i] || !names(*k.kids[i]))
        continue;
      const ir::Node* other = flow::stripCasts(k.kids[1 - i]);
      const bool nothing = other && other->kind == K::IntegerLiteral && other->intValue &&
                           *other->intValue >= -1 && *other->intValue <= 1;
      if (!nothing)
        return true;
    }
    return false;
  });
}

/// The value without the conversions it went through.
engine::Value unconverted(const engine::Universe& u, engine::Value v) {
  while (v.isSym()) {
    const engine::SymInfo& info = u.sym(v.id);
    if (info.op.rfind("cast", 0) != 0 || info.args.size() != 1)
      break;
    v = info.args[0];
  }
  return v;
}

/// The member or global `n` names, or -1; `locals`: of the function.
int shared(const ir::Node* n, const std::set<int>& locals) {
  n = flow::stripCasts(n);
  if (!n || n->declId < 0)
    return -1;
  if (n->kind == K::MemberRef)
    return n->declId;
  if (n->kind != K::DeclRef || locals.count(n->declId) ||
      (n->type && n->type->canonicalKind == ir::Type::Kind::Function))
    return -1;
  return n->declId;
}

std::optional<long long> literal(const ir::Node* n) {
  n = flow::stripCasts(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::IntegerLiteral)
    return n->intValue;
  if (n->kind == K::SizeOf)
    return n->sizeValue;
  return std::nullopt;
}

/// The conditions `a && b` is made of.
void conjuncts(const ir::Node* n, std::vector<const ir::Node*>& out) {
  n = flow::stripCasts(n);
  if (!n)
    return;
  if (n->kind == K::Binary && n->opSpelling == "&&" && n->kids.size() == 2) {
    conjuncts(n->kids[0], out);
    conjuncts(n->kids[1], out);
    return;
  }
  out.push_back(n);
}

/// What a loop counts `counter` up to: a member or global of `counter < m`.
struct UpTo {
  int decl = -1;
  bool inclusive = false;
  std::string text;
};

std::optional<UpTo> countedTo(const ir::Node& loop, int counter, const std::set<int>& locals) {
  const ir::Node* cond = nullptr;
  if (loop.kind == K::While && loop.kids.size() == 2) {
    cond = loop.kids[0];
  } else if (loop.kind == K::For && loop.kids.size() > 1) {
    const size_t parts = loop.kids.size() - 1;
    const std::string roles = loop.stringValue.size() == parts ? loop.stringValue
                              : parts == 3                     ? std::string("icn")
                                                               : std::string();
    for (size_t i = 0; i < roles.size(); ++i) {
      if (roles[i] == 'c')
        cond = loop.kids[i];
    }
  }
  const std::map<int, int> changed = written(loop);
  if (!cond || !changed.count(counter))
    return std::nullopt;
  std::vector<const ir::Node*> parts;
  conjuncts(cond, parts);
  std::optional<UpTo> out;
  for (const ir::Node* c : parts) {
    if (c->kind != K::Binary || c->kids.size() != 2 || variable(c->kids[0]) != counter ||
        (c->opSpelling != "<" && c->opSpelling != "<="))
      continue;
    const int decl = shared(c->kids[1], locals);
    if (decl >= 0)
      out = UpTo{decl, c->opSpelling == "<=", textOf(c->kids[1])};
  }
  // Any limit of the counter in the loop (`i < 4`, `if (i >= N) break`).
  const bool limited = any(loop, [&](const ir::Node& k) {
    if (k.kind != K::Binary || k.kids.size() != 2 || !isComparisonText(k.opSpelling) ||
        k.opSpelling == "==" || k.opSpelling == "!=")
      return false;
    for (int i = 0; i < 2; ++i) {
      const auto v = literal(k.kids[1 - i]);
      if (variable(k.kids[i]) == counter && v && *v > 0)
        return true;
    }
    return false;
  });
  return limited ? std::nullopt : out;
}

/// An `if` or a loop of `function` compares `decl` with a constant: it is
/// limited there. (`min(n, 4)` limits only its own result.)
bool guarded(const ir::Node& function, int decl) {
  const auto bounds = [&](const ir::Node& k) {
    if (k.kind != K::Binary || k.kids.size() != 2 || !isComparisonText(k.opSpelling) ||
        k.opSpelling == "==" || k.opSpelling == "!=")
      return false;
    for (int i = 0; i < 2; ++i) {
      const ir::Node* x = flow::stripCasts(k.kids[i]);
      const auto v = literal(k.kids[1 - i]);
      if (x && (x->kind == K::MemberRef || x->kind == K::DeclRef) && x->declId == decl && v &&
          *v > 0)
        return true;
    }
    return false;
  };
  return any(function, [&](const ir::Node& k) {
    if (k.kind == K::If && !k.kids.empty() && k.kids[0])
      return any(*k.kids[0], bounds);
    if (!isLoop(k) || k.kids.empty())
      return false;
    const ir::Node* body = k.kind == K::DoWhile ? k.kids.front() : k.kids.back();
    return std::any_of(k.kids.begin(), k.kids.end(), [&](const ir::Node* part) {
      return part && part != body && any(*part, bounds);
    });
  });
}

} // namespace

std::vector<OpenIndex> openIndexes(const ir::TranslationUnit& tu, const ir::Node& function,
                                   const std::map<int, engine::IndexFact>& facts) {
  std::set<int> locals;
  each(function, [&](const ir::Node& n) {
    if ((n.kind == K::Var || n.kind == K::ParmVar) && n.declId >= 0)
      locals.insert(n.declId);
  });
  std::vector<OpenIndex> out;
  std::set<int> seen; ///< one report per member: its arrays share the cause
  std::vector<const ir::Node*> loops;

  const auto look = [&](const ir::Node& n, bool write) {
    const ir::Node* array = flow::stripCasts(n.kids[0]);
    if (!array || !array->type || !array->type->arraySize || *array->type->arraySize < 2)
      return;
    const auto length = static_cast<long long>(*array->type->arraySize);
    const ir::Node* index = flow::stripCasts(n.kids[1]);
    if (index && index->kind == K::Unary && !index->kids.empty() &&
        (index->opSpelling == "++" || index->opSpelling == "--"))
      index = flow::stripCasts(index->kids[0]);
    std::optional<UpTo> bound;
    int decl = shared(index, locals);
    if (decl < 0) {
      const int counter = variable(index);
      for (auto it = loops.rbegin(); counter >= 0 && it != loops.rend(); ++it) {
        if (written(**it).count(counter)) {
          bound = countedTo(**it, counter, locals);
          break;
        }
      }
      if (!bound)
        return;
      decl = bound->decl;
    }
    const auto fact = facts.find(decl);
    if (fact == facts.end() || seen.count(decl))
      return;
    const engine::IndexFact& f = fact->second;
    // `m` itself must stay below the length; a loop below it may reach it.
    const long long most = bound && !bound->inclusive ? length : length - 1;
    const std::string name = bound ? bound->text : textOf(index);
    const std::string array_ =
        "'" + textOf(n.kids[0]) + "' (" + std::to_string(length) + " elements)";
    const std::string subject = bound ? "index '" + textOf(index) + "' of " + array_ +
                                            " is counted up to '" + name + "', which "
                                      : "index '" + name + "' of " + array_ + " ";
    std::string why;
    if (const auto clamp = f.clamped.find(length);
        bound && clamp != f.clamped.end() && !guarded(function, decl))
      why = subject + "only this loop does not also stop at " + std::to_string(length) + " (line " +
            std::to_string(clamp->second) + " does)";
    if (why.empty() && !f.tested && f.read > most)
      why = subject + (bound ? "" : "is not tested: it ") + "may be up to " +
            std::to_string(f.read) + " after the read at line " + std::to_string(f.readAt) +
            (bound ? " and nothing tests it" : "");
    if (why.empty())
      return;
    // What this function itself gives the member may be all it can be.
    if (!bound && any(function, [&](const ir::Node& k) {
          return k.kind == K::Binary && k.opSpelling == "=" && k.kids.size() == 2 &&
                 shared(k.kids[0], locals) == decl && literal(k.kids[1]).has_value();
        }))
      return;
    seen.insert(decl);
    out.push_back({&n, textOf(index), why, write});
  };

  std::function<void(const ir::Node&, bool)> visit = [&](const ir::Node& n, bool write) {
    const bool loop = isLoop(n);
    if (loop)
      loops.push_back(&n);
    if (n.kind == K::ArraySubscript && n.kids.size() == 2)
      look(n, write);
    const bool assigns = n.kind == K::Binary && flow::isAssignment(n);
    const bool changes =
        n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--" || n.opSpelling == "&");
    const bool through = n.kind == K::ArraySubscript || n.kind == K::MemberRef ||
                         n.kind == K::ParenExpr || n.kind == K::Unexposed;
    for (size_t i = 0; i < n.kids.size(); ++i) {
      if (n.kids[i])
        visit(*n.kids[i], (i == 0 && (assigns || changes || (through && write))));
    }
    if (loop)
      loops.pop_back();
  };
  visit(function, false);
  return out;
}

std::optional<std::string> unguardedLength(const engine::Context& context, const ir::Node& call,
                                           const engine::Value& length,
                                           const engine::Memory& target,
                                           const std::optional<engine::Memory>& source) {
  if (!length.isSym() || call.kids.size() < 4 || !target.sized || !target.size.exact() ||
      !target.offset.exact() || target.storage == engine::Storage::Heap)
    return std::nullopt;
  const long long room = *target.size.lo - *target.offset.lo;
  if (room <= 1 || engine::boundsOf(context, length).hi)
    return std::nullopt;
  const engine::Universe& u = context.universe();
  const engine::Value base = unconverted(u, length);
  if (!base.isSym())
    return std::nullopt;
  // `n & 3` and `n % 4` have a limit whatever `n` is.
  if (const engine::SymInfo& made = u.sym(base.id);
      (made.op == "&" || made.op == "%") &&
      std::any_of(made.args.begin(), made.args.end(),
                  [](const engine::Value& a) { return a.kind == engine::Value::Kind::Int; }))
    return std::nullopt;
  // The path may bound a computed length (`n & 3`, `n - k < 4`) where the
  // numbers it is computed from have no bounds.
  for (const engine::Value& x : {length, base}) {
    const auto own = u.sym(x.id).type;
    if (const auto known = context.range(x); known && own && known->hi < midend::typeRange(*own).hi)
      return std::nullopt;
  }
  // Anything the path says that holds the length down is a check not followed
  // here: `len < x`, `len == x`, and `x < len` that failed.
  for (const engine::Relation& r : context.state().relations) {
    for (const bool left : {true, false}) {
      const engine::Value y = unconverted(u, left ? r.a : r.b);
      if (y.isSym() && y.id == base.id && (r.op == 0 ? r.truth : r.truth == left))
        return std::nullopt;
    }
  }
  const std::string holds = "'" + textOf(call.kids[1]) + "' holds " + std::to_string(room);
  const std::string name =
      "length '" + textOf(call.kids[3]) + "' of '" + textOf(call.kids[0]) + "'";
  const int decl = variable(call.kids[3]);
  if (decl >= 0 && testedAgainst(context.function(), decl, room))
    return name + " is tested against the size elsewhere but not limited on this path; " + holds +
           " bytes";
  if (decl >= 0 && compared(context.function(), decl))
    return std::nullopt;
  const auto& type = u.sym(base.id).type;
  if (!source || !source->object || !type || type->width > 16 ||
      midend::typeRange(*type).hi <= room)
    return std::nullopt;
  const engine::RegionId data = u.rootOf(source->object);
  if (data == u.rootOf(target.object))
    return std::nullopt;
  for (const auto& [region, value] : context.state().store) {
    if (value.isSym() && value.id == base.id && u.get(region).kind == engine::RegionKind::Element &&
        u.rootOf(region) == data)
      return name + " is read from the data being copied and nothing limits it; " + holds +
             " bytes";
  }
  return std::nullopt;
}

bool writtenUntilTheData(const ir::Node& function, const ir::Node& subscript) {
  // Asked at every path step: the loops of one function are read once.
  struct Cache {
    const ir::Node* function = nullptr;
    int id = -1;
    std::string name;
    std::set<const ir::Node*> writes;
  };
  static thread_local Cache cache;
  if (cache.function != &function || cache.id != function.id || cache.name != function.name)
    cache = {&function, function.id, function.name, writesUntilTheData(function)};
  return cache.writes.count(&subscript) != 0;
}

} // namespace kagami::checkers
