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

/// The function compares the variable with something: that may well be its
/// limit, also where the path engine does not follow it.
bool compared(const ir::Node& function, int decl) {
  return any(function, [&](const ir::Node& k) {
    return k.kind == K::Binary && isComparisonText(k.opSpelling) &&
           any(k, [&](const ir::Node& x) { return x.kind == K::DeclRef && x.declId == decl; });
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

} // namespace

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
  // Anything said of the length, whichever way, is a check not followed here.
  for (const engine::Relation& r : context.state().relations) {
    for (const engine::Value& x : {r.a, r.b}) {
      const engine::Value y = unconverted(u, x);
      if (y.isSym() && y.id == base.id)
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
