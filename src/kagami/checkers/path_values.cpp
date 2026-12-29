// src/kagami/checkers/path_values.cpp

#include "checkers/path_values.h"

#include "midend/int_type.h"

#include <algorithm>
#include <climits>

namespace kagami::checkers {

using engine::Value;
using K = ir::Node::Kind;

namespace {

std::optional<long long> combine(const std::string& op, std::optional<long long> a,
                                 std::optional<long long> b) {
  if (!a || !b)
    return std::nullopt;
  const auto r = midend::rangeBinaryOp(op, midend::rangeOf(*a), midend::rangeOf(*b));
  if (r.overflow || !r.range.valid)
    return std::nullopt;
  return r.range.lo;
}

bool sameValue(const Value& a, const Value& b) {
  return a.kind == b.kind && a.id == b.id && a.bits == b.bits;
}

/// The least `a - b` the comparisons of the path allow (`if (b > a) b = a`).
std::optional<long long> leastDifference(const engine::Context& context, const Value& a,
                                         const Value& b) {
  if (sameValue(a, b))
    return 0;
  std::optional<long long> least;
  for (const engine::Relation& r : context.state().relations) {
    if (r.op != 0 && r.truth && sameValue(r.a, b) && sameValue(r.b, a))
      least = std::max(least.value_or(0), r.op == 1 ? 1LL : 0LL); // b <(=) a
    if (r.op != 0 && !r.truth && sameValue(r.a, a) && sameValue(r.b, b))
      least = std::max(least.value_or(0), r.op == 2 ? 1LL : 0LL); // !(a <(=) b)
  }
  return least;
}

void tighten(Bounds& to, const Bounds& by) {
  if (by.lo)
    to.lo = to.lo ? std::max(*to.lo, *by.lo) : *by.lo;
  if (by.hi)
    to.hi = to.hi ? std::min(*to.hi, *by.hi) : *by.hi;
}

Bounds bounds(const engine::Context& context, const Value& v, int depth);

/// Bounds of an interned expression from those of its operands; nullopt for
/// anything that is not arithmetic.
std::optional<Bounds> derived(const engine::Context& context, const engine::SymInfo& info,
                              int depth) {
  const std::string& op = info.op;
  if (info.args.size() == 1) {
    const Bounds a = bounds(context, info.args[0], depth);
    if (op == "-")
      return subtract({0, 0}, a);
    if (op.rfind("cast", 0) == 0 && info.type) {
      const auto type = midend::typeRange(*info.type);
      const bool fits = a.lo && a.hi && *a.lo >= type.lo && *a.hi <= type.hi;
      return fits ? a : Bounds{};
    }
    return std::nullopt;
  }
  if (info.args.size() != 2 || (op != "+" && op != "-" && op != "*" && op != "/" && op != "%" &&
                                op != "<<" && op != ">>" && op != "&"))
    return std::nullopt;
  const Bounds a = bounds(context, info.args[0], depth);
  const Bounds b = bounds(context, info.args[1], depth);
  Bounds out;
  const bool natural = a.lo && *a.lo >= 0;
  if (op == "+") {
    out = add(a, b);
  } else if (op == "-") {
    out = subtract(a, b);
    if (const auto least = leastDifference(context, info.args[0], info.args[1]))
      tighten(out, {least, std::nullopt});
  } else if (op == "*") {
    out = multiply(a, b);
  } else if (op == "/" && b.exact() && *b.lo > 0) {
    out = {combine("/", a.lo, b.lo), combine("/", a.hi, b.lo)};
  } else if (op == "%" && b.exact() && *b.lo > 0 && natural && a.hi) {
    out = {0, std::min(*a.hi, *b.lo - 1)};
  } else if (op == "<<" && b.exact() && *b.lo >= 0 && *b.lo < 62 && natural) {
    out = multiply(a, {1LL << *b.lo, 1LL << *b.lo});
  } else if (op == ">>" && b.exact() && *b.lo >= 0 && *b.lo < 63 && natural) {
    out = {*a.lo >> *b.lo, std::nullopt};
    if (a.hi)
      out.hi = *a.hi >> *b.lo;
  } else if (op == "&" && natural && a.hi && b.lo && *b.lo >= 0 && b.hi) {
    out = {0, std::min(*a.hi, *b.hi)};
  }
  return out;
}

Bounds bounds(const engine::Context& context, const Value& v, int depth) {
  if (v.kind == Value::Kind::Int) {
    if (!v.type.isSigned && v.type.width >= 64 && v.bits < 0)
      return {}; // above LLONG_MAX
    return {v.bits, v.bits};
  }
  if (!v.isSym() || depth > 6)
    return {};
  const engine::SymInfo& info = context.universe().sym(v.id);
  if (info.pointer)
    return {};
  const auto facts = context.knownRange(v);
  if (facts && facts->lo == facts->hi)
    return {facts->lo, facts->lo};

  // Sides which only reflect the limit of a type are no evidence (Facts).
  const engine::Facts* open = context.facts(v);
  const bool lowOpen = open && open->openLow, highOpen = open && open->openHigh;

  Bounds out;
  const auto from =
      info.interned ? derived(context, info, depth + 1) : std::optional<Bounds>(std::nullopt);
  if (from) {
    out = *from;
    if (info.type) { // outside the type: the operation wraps or overflows
      const auto type = midend::typeRange(*info.type);
      const auto outside = [&](const std::optional<long long>& x) {
        return x && (*x < type.lo || *x > type.hi);
      };
      if (outside(out.lo) || outside(out.hi))
        out = {};
    }
    // A condition can only tighten what the operands give.
    if (facts && out.lo && !lowOpen)
      out.lo = std::max(*out.lo, facts->lo);
    if (facts && out.hi && !highOpen)
      out.hi = std::min(*out.hi, facts->hi);
  } else if (facts) {
    const auto type = info.type ? midend::typeRange(*info.type) : midend::IntRange{};
    if (!lowOpen && (!info.type || facts->lo != type.lo))
      out.lo = facts->lo;
    if (!highOpen && (!info.type || facts->hi != type.hi))
      out.hi = facts->hi;
  }

  // Comparisons between two unknown values.
  const auto same = [&](const Value& x) { return x.isSym() && x.id == v.id; };
  for (const engine::Relation& r : context.state().relations) {
    if (r.op == 0 || same(r.a) == same(r.b))
      continue;
    const long long strict = (r.op == 1) == r.truth ? 1 : 0;
    const Bounds other = bounds(context, same(r.a) ? r.b : r.a, depth + 2);
    Bounds limit;
    if (same(r.a) == r.truth) // v <(=) b, or !(a <(=) v)
      limit.hi = combine("-", other.hi, strict);
    else
      limit.lo = combine("+", other.lo, strict);
    tighten(out, limit);
  }
  return out;
}

long long pointeeSize(const ir::Node* expr) {
  while (expr && !expr->type && expr->kids.size() == 1)
    expr = expr->kids.front();
  const ir::Type* t = expr ? expr->type : nullptr;
  const ir::Type* to = !t ? nullptr : t->pointee ? t->pointee : t->elementType;
  return to ? to->sizeBytes : 0;
}

/// `index <= size` is all the path knows: they may be equal.
bool mayEqual(const engine::Context& context, const Value& index, const Value& size) {
  bool atMost = false;
  for (const engine::Relation& r : context.state().relations) {
    if (r.op == 0)
      continue;
    if (sameValue(r.a, index) && sameValue(r.b, size) && r.truth) {
      if (r.op == 1)
        return false;
      atMost = true;
    }
    if (sameValue(r.a, size) && sameValue(r.b, index) && !r.truth) {
      if (r.op == 2)
        return false;
      atMost = true;
    }
  }
  return atMost;
}

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::Cast) &&
         !n->kids.empty())
    n = n->kids.back();
  return n;
}

/// Check `length` bytes at `start` against the object; `what` names it.
void check(std::vector<Overrun>& out, const Target& target, const Bounds& start,
           const Bounds& length, Overrun what, const std::string& subject) {
  if (length.hi && *length.hi <= 0)
    return;
  if ((start.lo && *start.lo < 0) || (start.hi && *start.hi < 0)) {
    what.kind = Overrun::Kind::Before;
    const long long at = start.lo && *start.lo < 0 ? *start.lo : *start.hi;
    what.detail = subject + " can go negative: reaches byte offset " + std::to_string(at) +
                  " (before the start)";
    what.value = start.str();
    out.push_back(what);
  }
  if (!target.capacity)
    return;
  // The end of the access: the largest one the path gives. The largest start
  // and the largest length may exclude each other (`memcpy(p + n, q, 8 - n)`),
  // so one is only combined with the other when that is a constant.
  std::optional<long long> end = combine("+", start.lo, length.lo);
  for (const auto& e : {length.exact() ? combine("+", start.hi, length.lo) : std::nullopt,
                        start.exact() ? combine("+", start.lo, length.hi) : std::nullopt}) {
    if (e && (!end || *e > *end))
      end = e;
  }
  if (end && *end > *target.capacity) {
    what.kind = Overrun::Kind::After;
    what.detail = subject + " can reach byte " + std::to_string(*end) + " of " +
                  std::to_string(*target.capacity) + " (past the end)";
    what.value = start.str();
    out.push_back(what);
  }
}

} // namespace

std::string Bounds::str() const {
  return "[" + (lo ? std::to_string(*lo) : std::string("?")) + ", " +
         (hi ? std::to_string(*hi) : std::string("?")) + "]";
}

Bounds boundsOf(const engine::Context& context, const Value& v) { return bounds(context, v, 0); }

Bounds add(const Bounds& a, const Bounds& b) {
  return {combine("+", a.lo, b.lo), combine("+", a.hi, b.hi)};
}

Bounds subtract(const Bounds& a, const Bounds& b) {
  return {combine("-", a.lo, b.hi), combine("-", a.hi, b.lo)};
}

Bounds multiply(const Bounds& a, const Bounds& b) {
  // A constant factor scales whichever sides are known.
  if (a.exact() || b.exact()) {
    const Bounds& x = a.exact() ? b : a;
    const auto c = a.exact() ? a.lo : b.lo;
    if (*c >= 0)
      return {combine("*", x.lo, c), combine("*", x.hi, c)};
    return {combine("*", x.hi, c), combine("*", x.lo, c)};
  }
  if (a.lo && b.lo && *a.lo >= 0 && *b.lo >= 0)
    return {combine("*", a.lo, b.lo), combine("*", a.hi, b.hi)};
  if (!a.lo || !a.hi || !b.lo || !b.hi)
    return {};
  Bounds out;
  for (const auto x : {a.lo, a.hi}) {
    for (const auto y : {b.lo, b.hi}) {
      const auto p = combine("*", x, y);
      if (!p)
        return {};
      out.lo = out.lo ? std::min(*out.lo, *p) : *p;
      out.hi = out.hi ? std::max(*out.hi, *p) : *p;
    }
  }
  return out;
}

std::vector<int> declsOf(const ir::Node& node) {
  std::vector<int> out;
  if ((node.kind == K::DeclRef || node.kind == K::Var) && node.declId >= 0)
    out.push_back(node.declId);
  for (const ir::Node* k : node.kids) {
    if (!k)
      continue;
    for (int d : declsOf(*k)) {
      if (std::find(out.begin(), out.end(), d) == out.end())
        out.push_back(d);
    }
  }
  return out;
}

bool settled(const engine::Context& context, const ir::Node& value) {
  return !context.incomplete() || declsOf(value).empty();
}

namespace {

/// A declared array keeps its size whatever statements are missing.
bool fixedSize(const engine::Context& context, const ir::Node* object) {
  object = unwrap(object);
  return !context.incomplete() || (object && object->type && object->type->arraySize);
}

} // namespace

std::string textOf(const ir::Node* n) {
  n = unwrap(n);
  if (!n)
    return {};
  const auto kid = [&](size_t i) {
    return i < n->kids.size() ? textOf(n->kids[i]) : std::string();
  };
  switch (n->kind) {
  case K::Binary:
    return kid(0) + " " + n->opSpelling + " " + kid(1);
  case K::Unary: {
    const bool step = n->opSpelling == "++" || n->opSpelling == "--";
    const ir::Node* to = n->kids.empty() ? nullptr : n->kids.front();
    while (to && !to->kids.empty() && to->kids.front()->loc.offset < to->loc.offset)
      to = to->kids.front();
    return step && to && n->loc.offset >= to->loc.offset ? kid(0) + n->opSpelling
                                                         : n->opSpelling + kid(0);
  }
  case K::ArraySubscript:
    return kid(0) + "[" + kid(1) + "]";
  case K::MemberRef:
    return n->kids.empty() ? n->name : kid(0) + "." + n->name;
  default:
    return n->name.empty() ? n->stringValue : n->name;
  }
}

std::optional<Target> targetOf(const engine::Context& context, const Value& pointer,
                               long long element) {
  const engine::Universe& u = context.universe();
  const auto heap = [&](engine::RegionId block, long long offset) -> std::optional<Target> {
    const engine::Object* o = context.objectAt(block);
    if (!o || !o->size)
      return std::nullopt;
    Target t;
    t.offset = {offset, offset};
    t.element = element;
    const Bounds count = boundsOf(context, o->size->first);
    const Bounds each = boundsOf(context, o->size->second);
    t.capacity = multiply(count, each).hi;
    // `n` blocks of `element` bytes, also spelled malloc(n * sizeof(T)).
    if (each.exact() && *each.lo == element) {
      t.count = o->size->first;
    } else if (each.exact() && *each.lo == 1 && o->size->first.isSym()) {
      const engine::SymInfo& info = u.sym(o->size->first.id);
      if (element == 1) {
        t.count = o->size->first;
      } else if (info.op == "*" && info.args.size() == 2) {
        for (int i = 0; i < 2; ++i) {
          const Bounds factor = boundsOf(context, info.args[i]);
          if (factor.exact() && *factor.lo == element)
            t.count = info.args[1 - i];
        }
      }
    }
    return t;
  };

  if (pointer.kind == Value::Kind::Addr) {
    const engine::Region& r = u.get(pointer.id);
    const bool indexed = r.kind == engine::RegionKind::Element && r.index >= 0;
    const engine::RegionId object = indexed ? r.parent : pointer.id;
    const long long index = indexed ? r.index : 0;
    if (const engine::Extent* e = u.extent(object)) {
      // An offset counted in another element type says nothing.
      if (index && element && element != e->element)
        return std::nullopt;
      Target t;
      t.offset = {index * e->element, index * e->element};
      t.capacity = e->bytes;
      t.element = e->element;
      return t;
    }
    if (u.get(object).kind == engine::RegionKind::Heap && (!index || element))
      return heap(object, index * element);
    return std::nullopt;
  }
  if (!pointer.isSym())
    return std::nullopt;
  const engine::SymInfo& info = u.sym(pointer.id);
  if (info.region && u.get(info.region).kind == engine::RegionKind::Heap)
    return heap(info.region, 0);
  if (info.args.size() != 2 || (info.op != "+" && info.op != "-") || !element)
    return std::nullopt;
  const auto isPointer = [&](const Value& v) {
    return v.kind == Value::Kind::Addr || (v.isSym() && u.sym(v.id).pointer);
  };
  const bool first = isPointer(info.args[0]);
  auto t = targetOf(context, info.args[first ? 0 : 1], element);
  if (!t || (t->element && t->element != element))
    return std::nullopt;
  const Bounds bytes = multiply(boundsOf(context, info.args[first ? 1 : 0]), {element, element});
  t->offset = info.op == "+" ? add(t->offset, bytes) : subtract(t->offset, bytes);
  t->count.reset(); // the size is no longer the limit of an index from here
  t->element = element;
  return t;
}

std::vector<Overrun> overruns(const engine::Context& context, const engine::IndexEvent& event) {
  std::vector<Overrun> out;
  const ir::Node& n = *event.node;
  if (!event.access || n.kids.size() < 2 || !n.type || !n.type->sizeBytes)
    return out;
  const ir::Node* base = n.kids[0];
  const ir::Node* index = n.kids[1];
  if (!pointeeSize(base) && pointeeSize(index))
    std::swap(base, index);
  if (!fixedSize(context, base) || !index || !settled(context, *index))
    return out;
  const long long size = n.type->sizeBytes;
  const auto target = targetOf(context, event.pointer, size);
  if (!target || (target->element && target->element != size && !target->offset.exact()))
    return out;

  Overrun what;
  what.node = event.node;
  const auto describe = [&](Overrun& o) {
    o.buffer = textOf(base);
    o.index = textOf(index);
    o.decls = declsOf(n);
    return "index '" + o.index + "' of buffer '" + o.buffer + "'";
  };
  if (target->count && mayEqual(context, event.index, *target->count)) {
    what.kind = Overrun::Kind::Equal;
    what.detail = describe(what) + " may equal the number of elements allocated";
    out.push_back(what);
    return out;
  }
  const Bounds i = boundsOf(context, event.index);
  if (target->count && sameValue(event.index, *target->count)) {
    what.kind = Overrun::Kind::After;
    what.detail = describe(what) + " equals the number of elements (past the end)";
    out.push_back(what);
    return out;
  }
  const Bounds start = add(target->offset, multiply(i, {size, size}));
  // Naming a sub-array (`a[n]` of `int a[n][m]`) reads nothing: one past is legal.
  const bool designates = n.type->arraySize.has_value();
  const long long length = designates ? 1 : size;
  Target object = *target;
  if (designates && object.capacity)
    ++*object.capacity;
  // The bounds of the index are in elements; say so in the note.
  check(out, object, start, {length, length}, what, {});
  for (Overrun& o : out) {
    const std::string subject = describe(o);
    o.detail =
        subject + (o.kind == Overrun::Kind::Before ? " can go negative: reaches " : " can reach ");
    const auto reach =
        o.kind == Overrun::Kind::Before ? (i.lo ? i.lo : i.hi) : (i.hi ? i.hi : i.lo);
    o.detail += reach ? std::to_string(*reach) : std::string("an index out of bounds");
    if (target->capacity)
      o.detail += " (length " + std::to_string(*target->capacity / size) + ")";
    o.value = i.str();
  }
  return out;
}

std::vector<Overrun> overruns(const engine::Context& context, const engine::DerefEvent& event) {
  std::vector<Overrun> out;
  if (context.incomplete()) // where a pointer points is path state
    return out;
  const ir::Node* n = event.node;
  // `p[i]` comes as an IndexEvent; a member access has no size of its own.
  if (!n || n->kind != K::Unary || n->opSpelling != "*" || !n->type || !n->type->sizeBytes ||
      n->type->arraySize)
    return out;
  const long long size = n->type->sizeBytes;
  const auto target = targetOf(context, event.pointer, size);
  if (!target)
    return out;
  Overrun what;
  what.node = n;
  what.buffer = textOf(n->kids.empty() ? nullptr : n->kids.front());
  what.index = what.buffer;
  what.decls = event.decls;
  check(out, *target, target->offset, {size, size}, what, "'*(" + what.buffer + ")'");
  return out;
}

std::vector<Overrun> overruns(const engine::Context& context, const engine::CallEvent& event) {
  std::vector<Overrun> out;
  const std::string& name = event.name;
  const auto argument = [&](size_t i) -> const ir::Node* {
    return i + 1 < event.node->kids.size() ? event.node->kids[i + 1] : nullptr;
  };
  // {pointer argument, count arguments}: the call touches that many bytes.
  struct Use {
    size_t pointer;
    int count, times;
  };
  std::vector<Use> uses;
  const size_t args = event.args.size();
  if (name == "memcpy" || name == "memmove" || name == "memcmp")
    uses = {{0, 2, -1}, {1, 2, -1}};
  else if (name == "memset" || name == "strncpy")
    uses = {{0, 2, -1}};
  else if (name == "snprintf" || name == "fgets")
    uses = {{0, 1, -1}};
  else if (name == "fread" || name == "fwrite")
    uses = {{0, 1, 2}};
  else if (name == "read" || name == "recv" || name == "write" || name == "send")
    uses = {{1, 2, -1}};

  const auto use = [&](size_t pointer, const Bounds& length) {
    const auto target = targetOf(context, event.args[pointer], 1);
    // Byte offsets are only known through byte pointers and whole objects.
    if (!target)
      return;
    if (!fixedSize(context, argument(pointer)))
      return;
    Overrun what;
    what.node = event.node;
    what.cause = argument(pointer);
    what.buffer = textOf(what.cause);
    what.index = what.buffer;
    what.decls = declsOf(*event.node);
    check(out, *target, target->offset, length, what,
          "'" + name + "' on buffer '" + what.buffer + "'");
  };
  for (const Use& u : uses) {
    if (u.pointer >= args || static_cast<size_t>(u.count) >= args ||
        (u.times >= 0 && static_cast<size_t>(u.times) >= args))
      continue;
    const ir::Node* amount = argument(u.count);
    const ir::Node* times = u.times >= 0 ? argument(u.times) : nullptr;
    if ((amount && !settled(context, *amount)) || (times && !settled(context, *times)))
      continue;
    Bounds length = boundsOf(context, event.args[u.count]);
    if (u.times >= 0)
      length = multiply(length, boundsOf(context, event.args[u.times]));
    use(u.pointer, length);
  }
  // The whole of a string literal is copied.
  if ((name == "strcpy" || name == "strcat") && args == 2) {
    const ir::Node* source = unwrap(argument(1));
    if (source && source->kind == K::StringLiteral && source->type && source->type->sizeBytes) {
      const long long bytes = source->type->sizeBytes;
      use(0, {bytes, bytes});
    }
  }
  return out;
}

} // namespace kagami::checkers
