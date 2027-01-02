// src/kagami/checkers/buffer_access.cpp

#include "checkers/buffer_access.h"

#include "checkers/data_bounds.h"
#include "checkers/path_values.h"
#include "engine/models.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

namespace kagami::checkers {

using engine::Bounds;
using engine::Context;
using engine::Linear;
using engine::Memory;
using engine::Storage;
using engine::Transfer;
using engine::Value;
using K = ir::Node::Kind;
using Kind = BufferFinding::Kind;

namespace {

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::Cast) &&
         !n->kids.empty())
    n = n->kids.back();
  return n;
}

const ir::Type* typeOf(const ir::Node* n) {
  while (n && !n->type && n->kids.size() == 1)
    n = n->kids.front();
  return n ? n->type : nullptr;
}

long long pointeeSize(const ir::Node* expr) {
  const ir::Type* t = typeOf(expr);
  const ir::Type* to = !t ? nullptr : t->pointee ? t->pointee : t->elementType;
  if (!to)
    return 0;
  return to->canonicalKind == ir::Type::Kind::Void ? 1 : to->sizeBytes;
}

/// A declared array keeps its size whatever statements are missing.
bool fixedSize(const Context& context, const ir::Node* object) {
  object = unwrap(object);
  return !context.incomplete() || (object && object->type && object->type->arraySize);
}

std::optional<long long> plusOf(std::optional<long long> a, std::optional<long long> b) {
  return engine::combine("+", a, b);
}

Bounds atLeastZero(Bounds b) {
  if (b.lo && *b.lo < 0)
    b.lo = 0;
  return b;
}

Bounds scaled(const Bounds& a, long long k) { return engine::multiply(a, {k, k}); }

std::optional<Linear> scaled(const std::optional<Linear>& a, long long k) {
  return engine::times(a, Linear::constant(k));
}

/// The smaller of two bounds (min(len, n)); a side needs both.
Bounds smaller(const Bounds& a, const Bounds& b) {
  Bounds out;
  if (a.lo && b.lo)
    out.lo = std::min(*a.lo, *b.lo);
  if (a.hi)
    out.hi = a.hi;
  if (b.hi)
    out.hi = out.hi ? std::min(*out.hi, *b.hi) : *b.hi;
  return out;
}

/// A variable the access uses is moved by more than one at a time (`i += 4`):
/// the sizes such loops run over are usually multiples of the step.
bool stridden(const ir::Node& function, const ir::Node& access) {
  std::set<int> used;
  const std::function<void(const ir::Node&)> collect = [&](const ir::Node& n) {
    if (n.kind == K::DeclRef && n.declId >= 0)
      used.insert(n.declId);
    for (const ir::Node* k : n.kids) {
      if (k)
        collect(*k);
    }
  };
  collect(access);
  const std::function<bool(const ir::Node&)> steps = [&](const ir::Node& n) {
    if (n.kind == K::Binary && n.kids.size() == 2 &&
        (n.opSpelling == "+=" || n.opSpelling == "-=")) {
      const ir::Node* to = unwrap(n.kids[0]);
      const ir::Node* by = unwrap(n.kids[1]);
      if (to && to->kind == K::DeclRef && used.count(to->declId) &&
          !(by && by->kind == K::IntegerLiteral && by->intValue == 1))
        return true;
    }
    return std::any_of(n.kids.begin(), n.kids.end(),
                       [&](const ir::Node* k) { return k && steps(*k); });
  };
  return steps(function);
}

/// The access names no number that may differ from run to run: `p[3]`,
/// `h->field`, not `p[i]` on the first round of a loop.
bool fixedPosition(const ir::Node& n) {
  if (n.kind == K::DeclRef)
    return !n.type || n.type->isPointer || n.type->arraySize;
  const size_t named = n.kind == K::Call ? 1 : 0; // the function called
  return std::all_of(n.kids.begin() + std::min(named, n.kids.size()), n.kids.end(),
                     [](const ir::Node* k) { return !k || fixedPosition(*k); });
}

enum class Side { None, Before, After };

/// A size the path does not show to be large enough: a block made here from an
/// unknown number, and a fixed part of it used.
struct Doubt {
  std::string why; ///< empty: the access is past the end on the path as it is
};

/// Whether the access is run more than once: where a loop is and how often it
/// ran says more of the size than one round of it does.
bool repeated(const Context& context, const ir::Node& access) {
  for (const auto& [head, loop] : context.state().loops) {
    if (loop.count > 0)
      return true;
  }
  const std::function<bool(const ir::Node&, bool)> inLoop = [&](const ir::Node& n, bool in) {
    if (&n == &access)
      return in;
    in = in || n.kind == K::For || n.kind == K::While || n.kind == K::DoWhile ||
         n.kind == K::ForRange;
    return std::any_of(n.kids.begin(), n.kids.end(),
                       [&](const ir::Node* k) { return k && inLoop(*k, in); });
  };
  return inLoop(context.function(), false);
}

/// The least the block may have when the number it was sized from can be small:
/// it is input nobody tested for a minimum, or a test let small values through
/// and the allocation adds to it (`malloc(n + 1)`: `n` may be next to nothing).
std::optional<long long> smallest(const Context& context, const Memory& m, std::string* why) {
  if (m.storage != Storage::Heap || !m.allocation || m.computed || m.member || !m.bytes ||
      m.bytes->isConstant() || m.bytes->scale <= 0 || m.size.hi)
    return std::nullopt;
  const Value n = Value::sym(m.bytes->sym);
  const auto type = context.universe().sym(n.id).type;
  const engine::Facts* f = context.facts(n);
  const bool tested = f && !f->openLow && !f->assumed &&
                      ((f->range && type && f->range->lo > midend::typeRange(*type).lo) ||
                       std::find(f->excluded.begin(), f->excluded.end(), 0) != f->excluded.end());
  const bool input = context.taintOf(n).has_value();
  if (tested && m.size.lo && (input || m.bytes->add > 0)) {
    *why = "the size is only known to be at least " + std::to_string(*m.size.lo) + " bytes";
    return m.size.lo;
  }
  if (!tested && !m.size.lo && input) {
    *why = "the size comes from input and is not tested for a minimum";
    return std::max(0LL, m.bytes->add);
  }
  return std::nullopt;
}

/// Whether the access leaves the object. `reach` receives the byte reached.
Side judge(const Context& context, const BufferAccess& a, long long* reach, Doubt* doubt) {
  const Memory& m = a.memory;
  if (a.length.hi && *a.length.hi <= 0)
    return Side::None;
  if (!m.sized || (m.overlapped && a.library))
    return Side::None;
  const Bounds& start = a.start;
  // What built the position and what was tested of it exclude each other
  // (`nhb += n; if (nhb <= 2044)`): no run takes this path.
  if (start.lo && start.hi && *start.lo > *start.hi)
    return Side::None;
  if (m.size.lo && m.size.hi && *m.size.lo > *m.size.hi)
    return Side::None;
  // A pointer computed back from a member may reach the record around it
  // (container_of).
  if (!(m.member && m.computed) && ((start.lo && *start.lo < 0) || (start.hi && *start.hi < 0))) {
    *reach = start.lo && *start.lo < 0 ? *start.lo : *start.hi;
    return Side::Before;
  }
  // The end of the access: the largest one the path gives. The largest start
  // and the largest length may exclude each other (`memcpy(p + n, q, 8 - n)`),
  // so one is only combined with the other when that is a constant.
  std::optional<long long> end = plusOf(start.lo, a.length.lo);
  for (const auto& e : {a.length.exact() ? plusOf(start.hi, a.length.lo) : std::nullopt,
                        start.exact() ? plusOf(start.lo, a.length.hi) : std::nullopt}) {
    if (e && (!end || *e > *end))
      end = e;
  }
  if (end && m.size.hi && *end > *m.size.hi) {
    *reach = *end;
    return Side::After;
  }
  // Both depend on the same unknown: `malloc(n)` and `p[n]`.
  const auto over = engine::difference(engine::plus(a.at, a.bytes), m.bytes);
  if (over && *over > 0 && m.bytes && !m.bytes->isConstant()) {
    *reach = *over;
    return Side::After;
  }
  if (a.length.hi && !a.length.lo)
    return Side::None;
  // `i < n` and `p[i + 1]` of `n` elements.
  if (a.at && m.bytes && a.bytes && a.bytes->isConstant() && a.node) {
    const auto past = engine::pastByOrder(context, *a.at, a.bytes->add, *m.bytes);
    if (past &&
        (!stridden(context.function(), *a.node) || context.taintOf(Value::sym(m.bytes->sym)))) {
      *reach = *past;
      doubt->why = "the index is only compared with what the block was sized from";
      return Side::After;
    }
  }
  // `uint16_t count = number * 2; p = malloc(count * k)` indexed up to `number`.
  if (a.at && m.bytes && engine::narrowedBelow(context, *a.at, *m.bytes)) {
    *reach = a.bytes ? a.bytes->add : 0;
    doubt->why = "the block was sized in a narrower type than the number that bounds the index";
    return Side::After;
  }
  // `malloc(n)` with an `n` that can be small, and `p[3]`.
  if (start.exact() && a.length.exact() && a.node && fixedPosition(*a.node) &&
      !repeated(context, *a.node)) {
    std::string why;
    const auto least = smallest(context, m, &why);
    const auto far = plusOf(start.lo, a.length.lo);
    if (least && far && *far > *least) {
      *reach = *far;
      doubt->why = why;
      return Side::After;
    }
  }
  return Side::None;
}

std::string bytesText(const Memory& m) {
  return m.size.hi ? std::to_string(*m.size.hi) : std::string("a symbolic number of");
}

int cweOf(const Memory& m, Side side, bool write) {
  if (side == Side::Before)
    return write ? 124 : 127;
  if (!write)
    return 126;
  return m.storage == Storage::Stack ? 121 : m.storage == Storage::Heap ? 122 : 787;
}

std::vector<int> taxonomy(int precise, bool write) {
  const int general = write ? 787 : 125;
  if (precise == general)
    return {general};
  return {general, precise};
}

/// A size that no allocation here shows: say where it was taken from. Writes
/// other files may make were not seen, so it is less sure.
void sourced(const Memory& m, BufferFinding& f) {
  if (!m.from)
    return;
  f.detail += "; " + *m.from;
  f.integrity = 2;
}

/// The finding of one access, if it leaves its object.
std::optional<BufferFinding> overflow(const Context& context, const BufferAccess& a,
                                      const std::string& subject, bool* doubted = nullptr) {
  long long reach = 0;
  Doubt doubt;
  const Side side = judge(context, a, &reach, &doubt);
  if (side == Side::None)
    return std::nullopt;
  BufferFinding f;
  f.kind = side == Side::Before ? Kind::Before : Kind::After;
  f.node = a.node;
  f.cause = a.pointer;
  f.buffer = textOf(a.pointer);
  f.index = f.buffer;
  f.decls = declsOf(*a.node);
  f.cwe = taxonomy(cweOf(a.memory, side, a.write), a.write);
  if (side == Side::Before)
    f.detail = subject + " can go negative: reaches byte offset " + std::to_string(reach) +
               " (before the start)";
  else if (!doubt.why.empty())
    f.detail = subject + " can reach past the end: " + doubt.why;
  else if (a.memory.size.hi)
    f.detail = subject + " can reach byte " + std::to_string(reach) + " of " + bytesText(a.memory) +
               " (past the end)";
  else
    f.detail = subject + " reaches " + std::to_string(reach) + " bytes past the end";
  sourced(a.memory, f);
  if (!doubt.why.empty())
    f.integrity = 2;
  if (doubted)
    *doubted = !doubt.why.empty();
  f.value = a.start.str();
  return f;
}

// --- subscripts and dereferences ---------------------------------------------

/// Heap block: the number of elements of `element` bytes, as a value.
std::optional<Value> elementCount(const Context& context, const Memory& m, long long element) {
  if (!m.object || m.computed || !m.offset.exact() || *m.offset.lo != 0)
    return std::nullopt;
  const engine::Object* o = context.objectAt(m.object);
  if (!o || !o->size)
    return std::nullopt;
  const Bounds each = engine::boundsOf(context, o->size->second);
  const Value& count = o->size->first;
  // `n` blocks of `element` bytes, also spelled malloc(n * sizeof(T)).
  if (each.exact() && *each.lo == element)
    return count;
  if (!each.exact() || *each.lo != 1 || !count.isSym())
    return std::nullopt;
  if (element == 1)
    return count;
  const engine::SymInfo& info = context.universe().sym(count.id);
  if (info.op != "*" || info.args.size() != 2)
    return std::nullopt;
  for (int i = 0; i < 2; ++i) {
    const Bounds factor = engine::boundsOf(context, info.args[i]);
    if (factor.exact() && *factor.lo == element)
      return info.args[1 - i];
  }
  return std::nullopt;
}

/// `index <= size` is all the path knows: they may be equal.
bool mayEqual(const Context& context, const Value& index, const Value& size) {
  bool atMost = false;
  for (const engine::Relation& r : context.state().relations) {
    if (r.op == 0)
      continue;
    if (engine::sameValue(r.a, index) && engine::sameValue(r.b, size) && r.truth) {
      if (r.op == 1)
        return false;
      atMost = true;
    }
    if (engine::sameValue(r.a, size) && engine::sameValue(r.b, index) && !r.truth) {
      if (r.op == 2)
        return false;
      atMost = true;
    }
  }
  return atMost;
}

/// The allocation is smaller than one object of the type it is used as.
void asAllocation(const Context& context, const BufferAccess& a, long long typeBytes,
                  BufferFinding& f) {
  const Memory& m = a.memory;
  if (f.kind != Kind::After || !m.allocation || m.storage != Storage::Heap || m.computed ||
      !m.size.exact() || typeBytes <= 1 || *m.size.lo >= typeBytes || !m.offset.exact() ||
      *m.offset.lo != 0 || !context.objectAt(m.object))
    return;
  f.kind = Kind::AllocSize;
  f.detail = "block of " + std::to_string(*m.size.lo) + " bytes is smaller than the " +
             std::to_string(typeBytes) + " bytes of the type it is used as";
  f.cwe = {131};
  f.eventAt = f.node;
  f.node = f.cause = m.allocation;
}

struct Subscript {
  const ir::Node* base = nullptr;
  const ir::Node* index = nullptr;
  long long size = 0;
};

std::optional<Subscript> subscript(const ir::Node& n) {
  if (n.kids.size() < 2 || !n.type || !n.type->sizeBytes)
    return std::nullopt;
  Subscript s{n.kids[0], n.kids[1], static_cast<long long>(n.type->sizeBytes)};
  if (!pointeeSize(s.base) && pointeeSize(s.index))
    std::swap(s.base, s.index);
  return s;
}

} // namespace

std::vector<BufferAccess> accessesOf(const Context& context, const engine::IndexEvent& event) {
  const ir::Node& n = *event.node;
  const auto s = subscript(n);
  if (!event.access || !s || !fixedSize(context, s->base) || !s->index ||
      !settled(context, *s->index))
    return {};
  const auto m = engine::memoryAt(context, event.pointer, s->size);
  // An unknown position counted in another element type says nothing.
  if (!m || (m->element && m->element != s->size && !m->offset.exact()))
    return {};
  BufferAccess a;
  a.node = event.node;
  a.pointer = s->base;
  a.memory = *m;
  a.write = event.write;
  a.amount = event.index;
  const Bounds i = engine::boundsOf(context, event.index);
  a.start = engine::together(m->offset, scaled(i, s->size));
  a.at = engine::plus(m->at, scaled(engine::linearOf(context, event.index), s->size));
  // Naming a sub-array (`a[n]` of `int a[n][m]`) reads nothing: one past is
  // legal.
  if (n.type->arraySize) {
    a.length = {1, 1};
    if (a.memory.size.hi)
      ++*a.memory.size.hi;
    a.at.reset();
  } else {
    a.length = {s->size, s->size};
    a.bytes = Linear::constant(s->size);
  }
  return {a};
}

namespace {

/// `p = &a[id]` with such an `id`: the pointer is made before the array, to be
/// used later.
std::optional<BufferFinding> wrappedAddress(const Context& context,
                                            const engine::IndexEvent& event) {
  if (!checkedOnlyAbove(context, event.index))
    return std::nullopt;
  const ir::Node& n = *event.node;
  const auto s = subscript(n);
  if (!s || !s->index || !fixedSize(context, s->base))
    return std::nullopt;
  const auto m = engine::memoryAt(context, event.pointer, s->size);
  if (!m || !m->sized || !m->offset.exact() || *m->offset.lo != 0)
    return std::nullopt;
  BufferFinding f;
  f.kind = Kind::Before;
  f.node = event.node;
  f.buffer = textOf(s->base);
  f.index = textOf(s->index);
  f.decls = declsOf(n);
  f.cwe = {787, 129};
  f.detail = "index '" + f.index + "' of buffer '" + f.buffer +
             "' can be negative: it was converted from an unsigned value another function "
             "read, and only its upper limit is checked";
  f.value = engine::boundsOf(context, event.index).str();
  return f;
}

} // namespace

std::optional<BufferFinding> bufferFinding(const Context& context,
                                           const engine::IndexEvent& event) {
  if (!event.access)
    return wrappedAddress(context, event);
  const auto accesses = accessesOf(context, event);
  if (accesses.empty())
    return std::nullopt;
  const BufferAccess& a = accesses.front();
  const ir::Node& n = *event.node;
  const Subscript s = *subscript(n);
  const std::string buffer = textOf(s.base), index = textOf(s.index);
  const std::string subject = "index '" + index + "' of buffer '" + buffer + "'";
  const auto named = [&](BufferFinding f) {
    f.buffer = buffer;
    f.index = index;
    f.decls = declsOf(n);
    f.cause = f.kind == Kind::AllocSize ? f.cause : nullptr;
    return f;
  };

  if (const auto count = elementCount(context, a.memory, s.size)) {
    BufferFinding f;
    f.node = event.node;
    f.cwe = taxonomy(cweOf(a.memory, Side::After, event.write), event.write);
    if (mayEqual(context, event.index, *count)) {
      f.kind = Kind::Equal;
      f.detail = subject + " may equal the number of elements allocated";
      sourced(a.memory, f);
      f.cwe = {193};
      return named(f);
    }
    if (engine::sameValue(event.index, *count)) {
      f.kind = Kind::After;
      f.detail = subject + " equals the number of elements (past the end)";
      sourced(a.memory, f);
      f.value = engine::boundsOf(context, event.index).str();
      return named(f);
    }
  }

  bool doubted = false;
  auto f = overflow(context, a, subject, &doubted);
  if (!f) {
    if (!a.memory.size.hi)
      return std::nullopt;
    BufferFinding missing;
    missing.node = event.node;
    if (checkedOnlyAbove(context, event.index)) {
      missing.kind = Kind::Before;
      missing.cwe = taxonomy(cweOf(a.memory, Side::Before, event.write), event.write);
      missing.detail = subject + " can be negative: it was converted from an unsigned value "
                                 "another function read, and only its upper limit is checked";
    } else if (event.write && writtenUntilTheData(context.function(), n)) {
      missing.kind = Kind::After;
      missing.cwe = taxonomy(cweOf(a.memory, Side::After, true), true);
      missing.detail = subject + " can pass the end (length " +
                       std::to_string(*a.memory.size.hi / s.size) +
                       "): the loop only stops when the data it reads says so";
    } else {
      return std::nullopt;
    }
    missing.value = engine::boundsOf(context, event.index).str();
    return named(missing);
  }
  if (doubted)
    return named(*f);
  // Say it in elements.
  const Bounds i = engine::boundsOf(context, event.index);
  const bool before = f->kind == Kind::Before;
  const auto reach = before ? (i.lo ? i.lo : i.hi) : (i.hi ? i.hi : i.lo);
  f->detail = subject + (before ? " can go negative: reaches " : " can reach ") +
              (reach ? std::to_string(*reach) : std::string("an index out of bounds"));
  if (a.memory.size.hi)
    f->detail += " (length " + std::to_string(*a.memory.size.hi / s.size) + ")";
  sourced(a.memory, *f);
  f->value = i.str();
  asAllocation(context, a, s.size, *f);
  return named(*f);
}

std::vector<BufferAccess> accessesOf(const Context& context, const engine::DerefEvent& event) {
  const ir::Node* n = event.node;
  // Where a pointer points is path state; `p[i]` comes as an IndexEvent.
  if (context.incomplete() || event.byCall || !n || !n->type || !n->type->sizeBytes)
    return {};
  BufferAccess a;
  a.node = n;
  a.write = event.write;
  long long size = n->type->sizeBytes, offset = 0, stride = size;
  if (n->kind == K::Unary && n->opSpelling == "*" && !n->kids.empty()) {
    if (n->type->arraySize)
      return {};
    a.pointer = n->kids.front();
  } else if (n->kind == K::MemberRef && n->fieldOffset >= 0 && !n->kids.empty()) {
    a.pointer = n->kids.front();
    const ir::Type* t = typeOf(a.pointer);
    if (!t || !t->isPointer)
      return {};
    offset = n->fieldOffset;
    stride = pointeeSize(a.pointer);
    // Of a member that is itself an array or record only the start is used.
    if (n->type->arraySize || n->type->canonicalKind == ir::Type::Kind::Record)
      size = 1;
  } else {
    return {};
  }
  const auto m = engine::memoryAt(context, event.pointer, stride);
  if (!m)
    return {};
  a.memory = *m;
  a.start = engine::add(m->offset, {offset, offset});
  a.at = engine::plus(m->at, Linear::constant(offset));
  a.length = {size, size};
  a.bytes = Linear::constant(size);
  return {a};
}

std::optional<BufferFinding> bufferFinding(const Context& context,
                                           const engine::DerefEvent& event) {
  const auto accesses = accessesOf(context, event);
  if (accesses.empty())
    return std::nullopt;
  const BufferAccess& a = accesses.front();
  const bool member = a.node->kind == K::MemberRef;
  const std::string subject = member ? "'" + textOf(a.pointer) + "->" + a.node->name + "'"
                                     : "'*(" + textOf(a.pointer) + ")'";
  auto f = overflow(context, a, subject);
  if (!f)
    return std::nullopt;
  // Before the start of an object a member access says nothing new.
  if (member && f->kind == Kind::Before)
    return std::nullopt;
  f->decls = event.decls;
  f->cause = nullptr;
  asAllocation(context, a, pointeeSize(a.pointer), *f);
  return f;
}

// --- library calls -----------------------------------------------------------

namespace {

/// What one call does with its arguments.
struct Call {
  const Context& context;
  const engine::CallEvent& event;
  const engine::TransferModel& model;

  const ir::Node* argument(int i) const {
    return i >= 0 && static_cast<size_t>(i + 1) < event.node->kids.size()
               ? event.node->kids[static_cast<size_t>(i + 1)]
               : nullptr;
  }
  bool has(int i) const { return i >= 0 && static_cast<size_t>(i) < event.args.size(); }

  /// Bytes per character.
  long long width() const {
    if (!model.wide)
      return 1;
    for (const int i : {model.dst, model.src}) {
      const long long s = has(i) ? pointeeSize(argument(i)) : 0;
      if (s == 2 || s == 4)
        return s;
    }
    return 4;
  }

  std::optional<Memory> memory(int i) const {
    if (!has(i) || !fixedSize(context, argument(i)))
      return std::nullopt;
    const Value& v = event.args[static_cast<size_t>(i)];
    if (context.nullness(v) == engine::Nullness::Null)
      return std::nullopt;
    const auto m = engine::memoryAt(context, v, pointeeSize(argument(i)));
    if (!m)
      return std::nullopt;
    return engine::wholeArray(context, *m);
  }

  /// The string argument `i` points to.
  engine::Length string(int i) const {
    if (const auto m = memory(i))
      return engine::lengthAt(context, *m, width());
    engine::Length none;
    none.chars.lo = 0;
    return none;
  }

  /// The count argument, in units of `unit` bytes.
  Bounds count(int i, long long unit) const {
    if (!has(i) || (argument(i) && !settled(context, *argument(i))))
      return {};
    return scaled(atLeastZero(engine::boundsOf(context, event.args[static_cast<size_t>(i)])), unit);
  }
  std::optional<Linear> term(int i, long long unit) const {
    if (!has(i))
      return std::nullopt;
    return scaled(engine::linearOf(context, event.args[static_cast<size_t>(i)]), unit);
  }

  std::optional<BufferAccess> access(int pointer, const Bounds& length,
                                     const std::optional<Linear>& bytes, bool write) const {
    const auto m = memory(pointer);
    if (!m)
      return std::nullopt;
    BufferAccess a;
    a.node = event.node;
    a.pointer = argument(pointer);
    a.memory = *m;
    a.start = m->offset;
    a.at = m->at;
    a.length = length;
    a.bytes = bytes;
    a.write = write;
    a.library = true;
    return a;
  }

  /// Read of the characters of a string: its first one and all it must have.
  std::optional<BufferAccess> readString(int i) const {
    const long long w = width();
    const engine::Length s = string(i);
    if (s.unterminated)
      return std::nullopt; // reported as such
    return access(i, {w, w}, Linear::constant(w), false);
  }

  std::string subject(int pointer) const {
    return "'" + event.name + "' on buffer '" + textOf(argument(pointer)) + "'";
  }
};

std::vector<BufferAccess> accesses(const Call& c) {
  const engine::TransferModel& t = c.model;
  const long long w = c.width();
  std::vector<BufferAccess> out;
  const auto add = [&](std::optional<BufferAccess> a) {
    if (a)
      out.push_back(*a);
  };
  const auto sized = [&](int pointer, long long unit, bool write) {
    auto a = c.access(pointer, c.count(t.count, unit), c.term(t.count, unit), write);
    if (a)
      a->amount = c.has(t.count) ? c.event.args[static_cast<size_t>(t.count)] : Value{};
    add(a);
  };
  /// A string of `s` characters and its terminator.
  const auto terminated = [&](int pointer, const engine::Length& s, bool write) {
    const Bounds chars = atLeastZero(s.chars);
    const Bounds length = scaled(engine::add(chars, {1, 1}), w);
    add(c.access(pointer, length, scaled(engine::plus(s.exact, Linear::constant(1)), w), write));
  };

  switch (t.op) {
  case Transfer::Copy:
  case Transfer::Fill:
  case Transfer::Compare: {
    const long long unit = t.wide ? w : 1;
    if (t.op == Transfer::Compare) {
      sized(t.dst, unit, false);
      sized(t.src, unit, false);
    } else {
      sized(t.dst, unit, true);
      if (t.op == Transfer::Copy)
        sized(t.src, unit, false);
    }
    break;
  }
  case Transfer::StrCopy: {
    const engine::Length s = c.string(t.src);
    if (!s.unterminated)
      terminated(t.dst, s, true);
    add(c.readString(t.src));
    break;
  }
  case Transfer::StrNCopy: {
    sized(t.dst, w, true); // always `count` characters: it pads
    const engine::Length s = c.string(t.src);
    if (!s.unterminated) { // at most `count` of the source are read
      Bounds read = smaller(engine::add(atLeastZero(s.chars), {1, 1}), c.count(t.count, 1));
      if (!s.chars.hi) // `count` alone says nothing about how long the source is
        read.hi.reset();
      add(c.access(t.src, scaled(read, w), std::nullopt, false));
    }
    break;
  }
  case Transfer::StrCat:
  case Transfer::StrNCat: {
    const engine::Length d = c.string(t.dst);
    engine::Length s = c.string(t.src);
    if (d.unterminated || (s.unterminated && t.op == Transfer::StrCat))
      break;
    if (t.op == Transfer::StrNCat) {
      const Bounds n = c.count(t.count, 1);
      if (s.unterminated) {
        s.chars = n;
      } else {
        // `n` alone says nothing about how long the source is.
        const bool known = s.chars.hi.has_value();
        s.chars = smaller(atLeastZero(s.chars), n);
        if (!known)
          s.chars.hi.reset();
      }
      s.exact.reset();
      if (s.chars.exact())
        s.exact = Linear::constant(*s.chars.lo);
    }
    engine::Length all;
    all.chars = engine::add(atLeastZero(d.chars), atLeastZero(s.chars));
    all.exact = engine::plus(d.exact, s.exact);
    terminated(t.dst, all, true);
    add(c.readString(t.src));
    break;
  }
  case Transfer::Format: {
    const auto f = engine::formatted(c.context, c.event.args, static_cast<size_t>(t.src));
    if (f) {
      engine::Length s;
      s.chars = f->chars;
      if (f->chars.exact())
        s.exact = Linear::constant(*f->chars.lo);
      terminated(t.dst, s, true);
    }
    break;
  }
  case Transfer::FormatN:
  case Transfer::StrLCopy:
  case Transfer::StrLCat: {
    // What is certainly written: the text and its terminator, cut at `count`.
    Bounds chars{0, std::nullopt};
    if (t.op == Transfer::FormatN) {
      if (c.has(t.src))
        if (const auto f = engine::formatted(c.context, c.event.args, static_cast<size_t>(t.src)))
          chars = f->chars;
    } else {
      chars = atLeastZero(c.string(t.src).chars);
    }
    const Bounds whole = engine::add(chars, {1, 1});
    const Bounds certain = smaller(whole, c.count(t.count, 1));
    add(c.access(t.dst, scaled({certain.lo, std::nullopt}, w), std::nullopt, true));
    break;
  }
  case Transfer::Line:
    break; // only its bound: see sizeArgument
  case Transfer::Write:
    sized(t.src, 1, false);
    break;
  case Transfer::WriteItems: {
    const Bounds n = engine::multiply(c.count(t.count, 1), c.count(t.times, 1));
    add(c.access(t.src, n, engine::times(c.term(t.count, 1), c.term(t.times, 1)), false));
    break;
  }
  case Transfer::Length:
  case Transfer::Duplicate:
    add(c.readString(t.src));
    break;
  case Transfer::Strings:
    add(c.readString(t.src));
    if (t.dst >= 0)
      add(c.readString(t.dst));
    break;
  case Transfer::Print:
  case Transfer::Scan:
  case Transfer::Gets:
  case Transfer::Read:
  case Transfer::ReadItems:
    break;
  }
  return out;
}

/// A bound given to the callee that the buffer cannot hold. The callee may
/// write less; for fgets, read, fread and snprintf it is still reported as the
/// overflow it allows, for strncat it is the argument that is wrong.
std::optional<BufferFinding> sizeArgument(const Call& c) {
  const engine::TransferModel& t = c.model;
  const long long w = c.width();
  std::optional<BufferAccess> a;
  switch (t.op) {
  case Transfer::Line:
    a = c.access(t.dst, c.count(t.count, w), c.term(t.count, w), true);
    break;
  case Transfer::Read:
    a = c.access(t.dst, c.count(t.count, 1), c.term(t.count, 1), true);
    break;
  case Transfer::ReadItems:
    a = c.access(t.dst, engine::multiply(c.count(t.count, 1), c.count(t.times, 1)),
                 engine::times(c.term(t.count, 1), c.term(t.times, 1)), true);
    break;
  case Transfer::FormatN:
  case Transfer::StrLCopy:
  case Transfer::StrLCat: {
    // Not when the whole output is known to fit.
    std::optional<long long> most;
    if (t.op == Transfer::FormatN) {
      if (c.has(t.src))
        if (const auto f = engine::formatted(c.context, c.event.args, static_cast<size_t>(t.src)))
          most = f->chars.hi;
    } else {
      most = c.string(t.src).chars.hi;
      if (t.op == Transfer::StrLCat)
        most = plusOf(most, c.string(t.dst).chars.hi);
    }
    a = c.access(t.dst, c.count(t.count, w), c.term(t.count, w), true);
    if (a && most && a->memory.size.lo && a->start.exact() &&
        (*most + 1) * w <= *a->memory.size.lo - *a->start.lo)
      return std::nullopt;
    break;
  }
  case Transfer::StrNCat: {
    // `n` bounds what is appended: it must leave room for what is there and
    // for the terminator.
    a = c.access(t.dst, {}, std::nullopt, true);
    if (!a)
      return std::nullopt;
    const engine::Length d = c.string(t.dst), s = c.string(t.src);
    const Bounds n = c.count(t.count, 1);
    if (!n.lo || !a->memory.sized || !a->memory.size.hi || !a->start.exact())
      return std::nullopt;
    const long long room = (*a->memory.size.hi - *a->start.lo) / w;
    const long long there = std::max(0LL, d.chars.lo.value_or(0));
    if (there + *n.lo < room || (d.chars.hi && s.chars.hi && *d.chars.hi + *s.chars.hi + 1 <= room))
      return std::nullopt;
    a->start = engine::add(a->start, {there * w, there * w});
    a->at = engine::plus(a->at, Linear::constant(there * w));
    a->length = scaled(engine::add(n, {1, 1}), w);
    break;
  }
  default:
    return std::nullopt;
  }
  if (!a)
    return std::nullopt;
  auto f = overflow(c.context, *a, c.subject(t.dst));
  if (f && f->kind == Kind::After && t.op == Transfer::StrNCat)
    f->kind = Kind::SizeArgument;
  return f;
}

/// `sizeof(p)` given as the size of what `p` points to.
std::optional<BufferFinding> sizeofPointer(const Call& c) {
  const engine::TransferModel& t = c.model;
  const ir::Node* n = unwrap(c.argument(t.count));
  if (!n || n->kind != K::SizeOf || n->opSpelling != "sizeof" || n->unevaluatedKids.empty())
    return std::nullopt;
  const ir::Node* of = unwrap(n->unevaluatedKids.front());
  if (!of || of->kind != K::DeclRef || of->declId < 0 || !of->type || !of->type->isPointer ||
      !of->type->pointee)
    return std::nullopt;
  const ir::Type& to = *of->type->pointee;
  const bool characters = engine::isCharacter(&to);
  const bool record =
      to.canonicalKind == ir::Type::Kind::Record && to.sizeBytes > of->type->sizeBytes;
  if (!characters && !record)
    return std::nullopt;
  for (const int i : {t.dst, t.src}) {
    const ir::Node* p = unwrap(c.argument(i));
    if (!p || p->kind != K::DeclRef || p->declId != of->declId)
      continue;
    BufferFinding f;
    f.kind = Kind::SizeArgument;
    f.node = c.event.node;
    f.cause = c.argument(t.count);
    f.buffer = f.index = p->name;
    f.decls = declsOf(*c.event.node);
    f.cwe = {131};
    f.detail = "'" + c.event.name + "' is given sizeof(" + p->name +
               "), the size of the pointer, not of what it points to";
    return f;
  }
  return std::nullopt;
}

/// A `%s` or `%[` conversion without a width stores as much as arrives.
std::optional<size_t> unboundedScan(const std::string& format) {
  size_t argument = 0;
  for (size_t i = 0; i + 1 < format.size(); ++i) {
    if (format[i] != '%')
      continue;
    ++i;
    if (format[i] == '%')
      continue;
    const bool skipped = format[i] == '*';
    if (skipped)
      ++i;
    bool width = false;
    for (; i < format.size() && std::isdigit(static_cast<unsigned char>(format[i])); ++i)
      width = true;
    bool allocated = false;
    for (; i < format.size() && std::string("hljztLqm").find(format[i]) != std::string::npos; ++i)
      allocated = allocated || format[i] == 'm';
    if (i >= format.size())
      break;
    if ((format[i] == 's' || format[i] == '[') && !width && !skipped && !allocated)
      return argument;
    if (format[i] == '[') { // skip the set
      i += i + 1 < format.size() && format[i + 1] == '^' ? 2 : 1;
      while (i + 1 < format.size() && format[i + 1] != ']')
        ++i;
      ++i;
    }
    if (!skipped)
      ++argument;
  }
  return std::nullopt;
}

std::optional<BufferFinding> unbounded(const Call& c) {
  const engine::TransferModel& t = c.model;
  BufferFinding f;
  f.kind = Kind::Unbounded;
  f.node = c.event.node;
  f.decls = declsOf(*c.event.node);
  if (t.op == Transfer::Gets) {
    f.cause = c.argument(t.dst);
    f.buffer = f.index = textOf(f.cause);
    f.cwe = {242, 120};
    f.detail = "'" + c.event.name + "' cannot be told the size of '" + f.buffer + "'";
    return f;
  }
  if (t.op != Transfer::Scan || !c.has(t.src))
    return std::nullopt;
  const auto format = c.memory(t.src);
  const ir::Node* literal =
      format && format->object ? c.context.universe().literal(format->object) : nullptr;
  const auto text = literal ? engine::literalText(*literal) : std::nullopt;
  const auto which = text ? unboundedScan(*text) : std::nullopt;
  if (!which)
    return std::nullopt;
  const int target = t.src + 1 + static_cast<int>(*which);
  if (!c.has(target))
    return std::nullopt;
  // sscanf of a string known to fit.
  if (c.event.name == "sscanf" || c.event.name == "swscanf") {
    const engine::Length s = c.string(0);
    const auto m = c.memory(target);
    if (m && m->sized && m->size.lo && s.chars.hi && (*s.chars.hi + 1) * c.width() <= *m->size.lo)
      return std::nullopt;
  }
  f.cause = c.argument(target);
  f.buffer = f.index = textOf(f.cause);
  f.cwe = {120};
  f.detail = "'" + c.event.name + "' stores a string of any length into '" + f.buffer +
             "' (no field width)";
  return f;
}

/// A string read from an object that holds no terminator.
std::optional<BufferFinding> noTerminator(const Call& c) {
  const engine::TransferModel& t = c.model;
  std::vector<int> read;
  switch (t.op) {
  case Transfer::StrCopy:
  case Transfer::StrLCopy:
  case Transfer::Length:
  case Transfer::Duplicate:
  case Transfer::Print:
    read = {t.src};
    break;
  case Transfer::StrCat:
  case Transfer::StrLCat:
    read = {t.dst, t.src};
    break;
  case Transfer::StrNCat:
    read = {t.dst};
    break;
  case Transfer::Strings:
    read = {t.src, t.dst};
    break;
  default:
    break;
  }
  if (t.op == Transfer::Print || t.op == Transfer::Format || t.op == Transfer::FormatN) {
    const int format = t.src;
    if (c.has(format))
      if (const auto f = engine::formatted(c.context, c.event.args, static_cast<size_t>(format)))
        for (const size_t i : f->strings)
          read.push_back(static_cast<int>(i));
  }
  for (const int i : read) {
    const auto m = c.memory(i);
    if (!m || m->overlapped)
      continue;
    const long long w = c.width();
    if (!engine::lengthAt(c.context, *m, w).unterminated)
      continue;
    BufferFinding f;
    f.kind = Kind::NoTerminator;
    f.node = c.event.node;
    f.cause = c.argument(i);
    f.buffer = f.index = textOf(f.cause);
    f.decls = declsOf(*c.event.node);
    f.cwe = {170, 126};
    f.detail = "'" + c.event.name + "' reads '" + f.buffer +
               "' as a string, but it holds no terminating NUL";
    return f;
  }
  return std::nullopt;
}

} // namespace

std::vector<BufferAccess> accessesOf(const Context& context, const engine::CallEvent& event) {
  const engine::TransferModel* model = engine::findTransfer(event.name);
  if (!model)
    return {};
  return accesses(Call{context, event, *model});
}

std::optional<BufferFinding> bufferFinding(const Context& context, const engine::CallEvent& event) {
  const engine::TransferModel* model = engine::findTransfer(event.name);
  if (!model)
    return std::nullopt;
  const Call c{context, event, *model};
  if (auto f = sizeofPointer(c))
    return f;
  if (auto f = unbounded(c))
    return f;
  if (auto f = noTerminator(c))
    return f;
  for (const BufferAccess& a : accesses(c)) {
    auto f = overflow(context, a, "'" + event.name + "' on buffer '" + textOf(a.pointer) + "'");
    if (!f)
      continue;
    // A block with room for the characters but not for the terminator.
    const Memory& m = a.memory;
    if (f->kind == Kind::After && a.write && m.allocation && m.storage == Storage::Heap) {
      const long long w = c.width();
      const auto over = engine::difference(engine::plus(a.at, a.bytes), m.bytes);
      const bool text = model->op == Transfer::StrCopy || model->op == Transfer::StrCat ||
                        model->op == Transfer::Format;
      const bool measured =
          m.bytes && m.bytes->sym && context.universe().sym(m.bytes->sym).op == "strlen";
      if (over && *over == w && (text || measured)) {
        f->kind = Kind::AllocSize;
        f->detail = "the block for '" + f->buffer + "' has no room for the terminating NUL that '" +
                    event.name + "' writes";
        f->cwe = {131, 122};
      }
    }
    return f;
  }
  if (model->op == Transfer::Copy && !model->wide && c.has(model->count)) {
    const auto target = c.memory(model->dst);
    const ir::Node* count = c.argument(model->count);
    if (target && count && settled(context, *count)) {
      if (const auto why =
              unguardedLength(context, *event.node, event.args[static_cast<size_t>(model->count)],
                              *target, c.memory(model->src))) {
        BufferFinding f;
        f.kind = Kind::After;
        f.node = event.node;
        f.cause = c.argument(model->dst);
        f.buffer = textOf(f.cause);
        f.index = f.buffer;
        f.decls = declsOf(*event.node);
        f.cwe = taxonomy(cweOf(*target, Side::After, true), true);
        f.detail = *why;
        return f;
      }
    }
  }
  return sizeArgument(c);
}

void reportBufferFinding(Context& context, const BufferFinding& finding, analysis::Defect base,
                         const char* eventKind) {
  base.taxonomy.cwe = finding.cwe;
  Context::Report r;
  r.defect = std::move(base);
  r.defect.notes.push_back(finding.detail);
  if (finding.integrity)
    r.defect.integrity = finding.integrity;
  r.sink = finding.node;
  r.cause = finding.cause;
  r.eventAt = finding.eventAt;
  r.eventKind = eventKind;
  r.symbol = finding.index;
  r.value = finding.value;
  r.decls = finding.decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
