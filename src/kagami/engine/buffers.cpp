// src/kagami/engine/buffers.cpp — memory views, strings and format lengths.

#include "engine/buffers.h"

#include "midend/int_type.h"

#include <algorithm>
#include <cctype>

namespace kagami::engine {

namespace {

std::optional<Linear> linear(const Context& context, const Value& v, int depth) {
  if (v.kind == Value::Kind::Int) {
    if (!v.type.isSigned && v.type.width >= 64 && v.bits < 0)
      return std::nullopt;
    return Linear::constant(v.bits);
  }
  if (!v.isSym() || v.id == 0)
    return std::nullopt;
  const SymInfo& info = context.universe().sym(v.id);
  if (info.pointer)
    return std::nullopt;
  if (const auto r = context.knownRange(v); r && r->lo == r->hi)
    return Linear::constant(r->lo);
  const Linear self{v.id, 1, 0};
  if (!info.interned || depth > 6)
    return self;
  if (info.args.size() == 1 && info.op.rfind("cast", 0) == 0 && info.type) {
    // A widening conversion keeps the value; so does a narrower one of a
    // string length in practice.
    const Value& from = info.args[0];
    if (from.isSym()) {
      const SymInfo& source = context.universe().sym(from.id);
      if (source.op == "strlen" || (source.type && source.type->width <= info.type->width))
        return linear(context, from, depth + 1);
    }
    return self;
  }
  if (info.args.size() != 2)
    return self;
  const auto a = [&] { return linear(context, info.args[0], depth + 1); };
  const auto b = [&] { return linear(context, info.args[1], depth + 1); };
  std::optional<Linear> out;
  if (info.op == "+") {
    out = plus(a(), b());
  } else if (info.op == "-") {
    out = plus(a(), times(b(), Linear::constant(-1)));
  } else if (info.op == "*") {
    out = times(a(), b());
  } else if (info.op == "<<") {
    const auto n = b();
    if (n && n->isConstant() && n->add >= 0 && n->add < 30)
      out = times(a(), Linear::constant(1LL << n->add));
  }
  return out ? out : self;
}

std::optional<long long> mul(std::optional<long long> a, long long b) { return combine("*", a, b); }

/// An object only known as what a pointer points to: there may be more of its
/// kind behind it.
bool manyRows(const Universe& u, RegionId object) {
  return u.get(object).parent == 0 && u.rootKind(object) == RegionKind::Pointee;
}

/// Memory of the object `object` itself, at offset 0.
Memory objectMemory(const Context& context, RegionId object) {
  const Universe& u = context.universe();
  Memory m;
  m.object = object;
  m.offset = {0, 0};
  const RegionKind root = u.rootKind(object);
  switch (root) {
  case RegionKind::Local:
    m.storage = Storage::Stack;
    break;
  case RegionKind::Global:
  case RegionKind::Literal:
    m.storage = Storage::Static;
    break;
  case RegionKind::Heap:
    m.storage = Storage::Heap;
    break;
  default:
    break;
  }
  for (RegionId r = object; r; r = u.get(r).parent)
    m.member = m.member || u.get(r).kind == RegionKind::Field;
  m.overlapped = u.overlapped(object);
  const Object* o = context.objectAt(u.rootOf(object));
  if (root == RegionKind::Heap && o) {
    m.allocation = o->allocNode;
    if (o->family == Family::None)
      m.storage = Storage::Stack; // alloca
  }
  // A heap block is as large as it was allocated, not as the array type it was
  // cast to (`rows = (int(*)[4])buf; rows[2]`), also when the size is lost.
  const bool block = root == RegionKind::Heap && u.get(object).parent == 0;
  const bool allocated = o && o->size && u.get(object).parent == 0;
  if (const Extent* e = allocated || block ? nullptr : u.extent(object)) {
    m.sized = true;
    m.size = {e->bytes, e->bytes};
    m.bytes = Linear::constant(e->bytes);
    m.element = e->element;
    // A member array at the end of an over-allocated record stands for more.
    if (u.get(object).kind == RegionKind::Field && root == RegionKind::Heap) {
      const RegionId parent = u.get(object).parent;
      const Object* block = u.get(parent).kind == RegionKind::Heap ? o : nullptr;
      const long long record = u.recordSize(object);
      if (block && block->size && record) {
        const Bounds bytes =
            multiply(boundsOf(context, block->size->first), boundsOf(context, block->size->second));
        if (!bytes.hi || *bytes.hi > record)
          m.sized = false;
      }
    }
    return m;
  }
  m.element = u.stride(object);
  if (allocated) {
    const Bounds count = boundsOf(context, o->size->first);
    const Bounds each = boundsOf(context, o->size->second);
    m.sized = true;
    m.from = u.sizeSource(object);
    m.size = multiply(count, each);
    m.bytes = times(linearOf(context, o->size->first), linearOf(context, o->size->second));
    if (each.exact() && *each.lo > 1)
      m.element = *each.lo;
  }
  return m;
}

std::optional<Memory> view(const Context& context, const Value& v, long long stride, int depth);

/// `s > buf` on the path bounds the offset of `s` by that of `buf`.
void byOrder(const Context& context, const Value& v, long long stride, int depth, Memory& m) {
  for (const Relation& r : context.state().relations) {
    if (r.op == 0 || sameValue(r.a, v) == sameValue(r.b, v))
      continue;
    const bool left = sameValue(r.a, v);
    const auto other = view(context, left ? r.b : r.a, stride, depth + 4);
    if (!other || other->object != m.object)
      continue;
    const long long strict = (r.op == 1) == r.truth ? 1 : 0;
    if (left != r.truth) { // v >(=) other
      const auto least = combine("+", other->offset.lo, strict);
      if (!least || (m.offset.lo && *m.offset.lo >= *least))
        continue;
      m.offset.lo = least;
      if (m.offset.hi && *m.offset.hi < *least)
        m.offset.hi.reset();
    } else { // v <(=) other: it only narrows what is known
      const auto most = combine("-", other->offset.hi, strict);
      if (!most || !m.offset.hi || *m.offset.hi <= *most)
        continue;
      m.offset.hi = most;
    }
    m.computed = true;
  }
}

std::optional<Memory> viewValue(const Context& context, const Value& v, long long stride,
                                int depth) {
  if (depth > 12)
    return std::nullopt;
  const Universe& u = context.universe();
  if (v.kind == Value::Kind::Addr) {
    const Region& r = u.get(v.id);
    const bool element = r.kind == RegionKind::Element;
    const RegionId object = element ? r.parent : v.id;
    Memory m = objectMemory(context, object);
    // What `int (*p)[4]` points to may be the first of any number of rows.
    if (stride && m.size.exact() && *m.size.lo == stride && manyRows(u, object))
      m.sized = false;
    if (element && r.index < 0) {
      m.offset = {};
      m.at.reset();
      m.computed = true;
    } else if (element && r.index > 0) {
      const long long size = m.element ? m.element : stride;
      if (!size)
        return std::nullopt;
      const auto bytes = mul(r.index, size);
      if (!bytes)
        return std::nullopt;
      m.offset = {*bytes, *bytes};
      m.at = Linear::constant(*bytes);
    }
    return m;
  }
  if (!v.isSym() || v.id == 0)
    return std::nullopt;
  const SymInfo& info = u.sym(v.id);
  if (!info.pointer)
    return std::nullopt;
  if (info.args.size() == 2 && (info.op == "+" || info.op == "-")) {
    if (!info.step)
      return std::nullopt;
    const auto isPointer = [&](const Value& x) {
      return x.kind == Value::Kind::Addr || (x.isSym() && u.sym(x.id).pointer);
    };
    const bool first = isPointer(info.args[0]);
    auto m = view(context, info.args[first ? 0 : 1], info.step, depth + 1);
    if (!m)
      return std::nullopt;
    const Value& n = info.args[first ? 1 : 0];
    const Bounds each{info.step, info.step};
    const Bounds bytes = multiply(boundsOf(context, n), each);
    auto term = times(linearOf(context, n), Linear::constant(info.step));
    if (info.op == "-") {
      m->offset = together(m->offset, subtract({0, 0}, bytes));
      term = times(term, Linear::constant(-1));
    } else {
      m->offset = together(m->offset, bytes);
    }
    m->at = plus(m->at, term);
    if (m->at && m->at->isConstant())
      m->offset = {m->at->add, m->at->add};
    m->computed = true;
    return m;
  }
  // A block behind a member has a size when another member counts it (T-96).
  if (info.region && (u.get(info.region).kind != RegionKind::Pointee || u.sizeSource(info.region)))
    return view(context, Value::address(info.region), stride, depth + 1);
  // What a parameter or a call result points to: the size is unknown.
  Memory m;
  m.object = info.region;
  m.offset = {0, 0};
  m.element = info.region ? u.stride(info.region) : 0;
  return m;
}

std::optional<Memory> view(const Context& context, const Value& v, long long stride, int depth) {
  auto m = viewValue(context, v, stride, depth);
  if (m && m->object && v.isSym())
    byOrder(context, v, stride, depth, *m);
  return m;
}

/// `v` is the symbol or computed from it.
bool mentions(const Universe& u, const Value& v, SymId sym, int depth = 0) {
  if (!v.isSym() || v.id == 0 || depth > 6)
    return false;
  if (v.id == sym)
    return true;
  for (const Value& a : u.sym(v.id).args) {
    if (mentions(u, a, sym, depth + 1))
      return true;
  }
  return false;
}

} // namespace

std::optional<long long> pastByOrder(const Context& context, const Linear& at, long long length,
                                     const Linear& size) {
  if (!at.sym || !size.sym || at.sym == size.sym || at.scale <= 0 || size.scale <= 0)
    return std::nullopt;
  const Universe& u = context.universe();
  const SymId i = at.sym, n = size.sym;
  // `if (i % 2) continue;` leaves no comparison of `i` itself behind.
  for (const auto& [sym, facts] : context.state().facts) {
    const std::string& op = u.sym(sym).op;
    if (sym != i && (op == "%" || op == "&") && mentions(u, Value::sym(sym), i))
      return std::nullopt;
  }
  std::optional<long long> least;
  for (const Relation& r : context.state().relations) {
    const bool left = mentions(u, r.a, i), right = mentions(u, r.b, i);
    if (!left && !right)
      continue;
    const auto a = linearOf(context, r.a), b = linearOf(context, r.b);
    if (r.op == 0) {
      // `i != 5` takes one value away; `i % 2 == 0` and `i == n - 1` say more.
      const auto& mine = left ? a : b;
      const auto& other = left ? b : a;
      if (!r.truth && mine && mine->sym == i && other && other->isConstant())
        continue;
      return std::nullopt;
    }
    // x < y or x <= y, as the path went.
    const auto& x = r.truth ? a : b;
    const auto& y = r.truth ? b : a;
    const long long strict = (r.op == 1) == r.truth ? 1 : 0;
    const bool sized = mentions(u, r.a, n) || mentions(u, r.b, n);
    if (x && x->sym == i && y && y->sym == n) {
      // Only `k * i + c <(=) size + d` with the same factor is worked out.
      if (x->scale <= 0 || at.scale % x->scale || (x->scale != 1 && strict))
        return std::nullopt;
      const long long k = at.scale / x->scale;
      if (k * y->scale != size.scale)
        return std::nullopt;
      const auto room = combine("-", combine("-", y->add, x->add), strict);
      const auto over =
          combine("+", combine("*", room, k), combine("-", at.add + length, size.add));
      if (!over)
        return std::nullopt;
      least = least ? std::min(*least, *over) : *over;
    } else if (sized && !(x && x->sym == n && y && y->sym == i)) {
      return std::nullopt; // limited by the size in a way not followed
    }
  }
  return least && *least > 0 ? least : std::nullopt;
}

bool narrowedBelow(const Context& context, const Linear& at, const Linear& size) {
  if (!at.sym || !size.sym || at.scale <= 0 || size.scale <= 0)
    return false;
  const Universe& u = context.universe();
  const SymInfo& cast = u.sym(size.sym);
  if (cast.op.rfind("cast", 0) != 0 || cast.args.size() != 1 || !cast.type || !cast.args[0].isSym())
    return false;
  const auto wide = linearOf(context, cast.args[0]);
  if (!wide || !wide->sym || wide->sym == size.sym || wide->scale <= 0)
    return false;
  const auto& source = u.sym(wide->sym).type;
  if (!source)
    return false;
  // The largest number the wide expression can be, by type or by a test.
  long long most = midend::typeRange(*source).hi;
  if (const Bounds b = boundsOf(context, Value::sym(wide->sym)); b.hi)
    most = std::min(most, *b.hi);
  const auto largest = combine("+", combine("*", most, wide->scale), wide->add);
  if (largest && *largest <= midend::typeRange(*cast.type).hi)
    return false;
  for (const Relation& r : context.state().relations) {
    if (r.op == 0)
      continue;
    const auto x = linearOf(context, r.truth ? r.a : r.b);
    const auto y = linearOf(context, r.truth ? r.b : r.a);
    if (x && y && x->sym == at.sym && y->sym == wide->sym)
      return true;
  }
  return false;
}

std::optional<Linear> linearOf(const Context& context, const Value& v) {
  return linear(context, v, 0);
}

std::optional<Linear> plus(const std::optional<Linear>& a, const std::optional<Linear>& b) {
  if (!a || !b || (a->sym && b->sym && a->sym != b->sym))
    return std::nullopt;
  const auto add = combine("+", a->add, b->add);
  const auto scale = combine("+", a->scale, b->scale);
  if (!add || !scale)
    return std::nullopt;
  return Linear{*scale ? (a->sym ? a->sym : b->sym) : 0, *scale, *add};
}

std::optional<Linear> times(const std::optional<Linear>& a, const std::optional<Linear>& b) {
  if (!a || !b || (a->sym && b->sym))
    return std::nullopt;
  const Linear& k = a->sym ? *b : *a;
  const Linear& x = a->sym ? *a : *b;
  const auto add = combine("*", x.add, k.add);
  const auto scale = combine("*", x.scale, k.add);
  if (!add || !scale)
    return std::nullopt;
  return Linear{*scale ? x.sym : 0, *scale, *add};
}

std::optional<long long> difference(const std::optional<Linear>& a,
                                    const std::optional<Linear>& b) {
  if (!a || !b || a->sym != b->sym || a->scale != b->scale)
    return std::nullopt;
  return combine("-", a->add, b->add);
}

std::optional<Memory> memoryAt(const Context& context, const Value& pointer, long long stride) {
  return view(context, pointer, stride, 0);
}

Memory wholeArray(const Context& context, Memory m) {
  const Universe& u = context.universe();
  while (m.object) {
    const Region r = u.get(m.object);
    if (r.kind != RegionKind::Element || r.index < 0)
      break;
    Memory outer = objectMemory(context, r.parent);
    const Extent* inner = u.extent(m.object);
    if (!inner || !outer.sized || manyRows(u, r.parent))
      break;
    const auto bytes = mul(r.index, inner->bytes);
    if (!bytes)
      break;
    outer.offset = add(m.offset, {*bytes, *bytes});
    outer.at = plus(m.at, Linear::constant(*bytes));
    outer.computed = m.computed;
    m = outer;
  }
  return m;
}

Length lengthAt(const Context& context, const Memory& m, long long width) {
  Length out;
  out.chars.lo = 0;
  if (!m.object || width <= 0 || !m.offset.exact() || *m.offset.lo < 0 || *m.offset.lo % width)
    return out;
  const long long at = *m.offset.lo / width;
  StringFact literal;
  const StringFact* f = nullptr;
  if (const ir::Node* node = context.universe().literal(m.object)) {
    literal = literalFact(*node);
    f = &literal;
  } else {
    f = context.state().strings.find(m.object);
  }
  if (!f || (f->width && f->width != width))
    return out;
  if (f->width == 0) { // zero filled
    out.chars = {0, 0};
    out.exact = Linear::constant(0);
    return out;
  }
  if (at == 0 && f->length.isSym() && f->length.id) {
    out.symbol = f->length;
    out.exact = linearOf(context, f->length);
    if (const Bounds b = boundsOf(context, f->length); b.lo && *b.lo > 0)
      out.chars.lo = *b.lo;
  }
  if (at > f->nonzero)
    return out;
  out.chars.lo = std::max(*out.chars.lo, f->nonzero - at);
  if (f->end && !f->limit && *f->end >= at) {
    out.chars.hi = *f->end - at;
    if (*f->end == f->nonzero)
      out.exact = Linear::constant(*f->end - at);
  }
  if (!f->end && m.sized && m.size.exact() && !m.overlapped && at * width < *m.size.lo) {
    const long long room = *m.size.lo / width;
    if (f->restUnset || f->nonzero >= room) {
      out.unterminated = true;
      out.chars = {room - at, std::nullopt};
    }
  }
  return out;
}

StringFact literalFact(const ir::Node& literal) {
  StringFact f;
  const ir::Type* t = literal.type;
  if (!t || !t->arraySize || !*t->arraySize)
    return f;
  const long long n = static_cast<long long>(*t->arraySize);
  f.width = std::max<long long>(1, t->sizeBytes / n);
  const auto text = literalText(literal);
  const long long length = text ? static_cast<long long>(text->size()) : n - 1;
  f.end = std::min(length, n - 1);
  // Without the spelling, an embedded NUL is possible.
  f.nonzero = text ? *f.end : 0;
  return f;
}

std::optional<std::string> literalText(const ir::Node& literal) {
  const std::string& s = literal.stringValue;
  std::string out;
  bool inside = false, any = false;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (!inside) {
      if (c == '"')
        inside = any = true;
      else if (c == 'R')
        return std::nullopt; // raw literal
      continue;
    }
    if (c == '"') {
      inside = false;
      continue;
    }
    if (c != '\\' || i + 1 >= s.size()) {
      out += c;
      continue;
    }
    const char e = s[++i];
    int digits = 0, limit = 0, value = 1;
    if (e >= '0' && e <= '7') {
      --i;
      limit = 3;
    } else if (e == 'x' || e == 'u' || e == 'U') {
      limit = e == 'x' ? 8 : e == 'u' ? 4 : 8;
    }
    if (limit) {
      value = 0;
      for (; digits < limit && i + 1 < s.size(); ++digits) {
        const unsigned char d = static_cast<unsigned char>(s[i + 1]);
        if (e >= '0' && e <= '7' ? d < '0' || d > '7' : !std::isxdigit(d))
          break;
        value |= d != '0';
        ++i;
      }
    }
    if (!value)
      return out; // the string ends at its first NUL
    out += '?';
  }
  return any ? std::optional<std::string>(out) : std::nullopt;
}

std::optional<Formatted> formatted(const Context& context, const std::vector<Value>& args,
                                   size_t format) {
  if (format >= args.size())
    return std::nullopt;
  const Universe& u = context.universe();
  const auto memory = memoryAt(context, args[format]);
  const ir::Node* literal = memory && memory->object ? u.literal(memory->object) : nullptr;
  if (!literal || !memory->offset.exact() || *memory->offset.lo != 0)
    return std::nullopt;
  const auto text = literalText(*literal);
  if (!text)
    return std::nullopt;
  const std::string& s = *text;
  Formatted out;
  long long lo = 0;
  std::optional<long long> hi = 0;
  size_t next = format + 1;
  const auto number = [&](size_t& i) -> std::optional<long long> {
    std::optional<long long> v;
    for (; i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) && v.value_or(0) < 100000;
         ++i)
      v = v.value_or(0) * 10 + (s[i] - '0');
    return v;
  };
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%') {
      ++lo;
      hi = combine("+", hi, 1);
      continue;
    }
    ++i;
    while (i < s.size() && std::string("-+ #0'").find(s[i]) != std::string::npos)
      ++i;
    std::optional<long long> width, precision;
    bool starWidth = false, starPrecision = false;
    if (i < s.size() && s[i] == '*') {
      starWidth = true;
      ++i;
      ++next;
    } else {
      width = number(i);
    }
    if (i < s.size() && s[i] == '.') {
      ++i;
      if (i < s.size() && s[i] == '*') {
        starPrecision = true;
        ++i;
        ++next;
      } else {
        precision = number(i).value_or(0);
      }
    }
    while (i < s.size() && std::string("hljztLqI").find(s[i]) != std::string::npos)
      ++i;
    if (i >= s.size())
      break;
    const char c = s[i];
    long long least = 0;
    std::optional<long long> most;
    if (c == '%') {
      least = 1;
      most = 1;
    } else if (c == 'c' || c == 'C') {
      least = most.emplace(1);
      ++next;
    } else if (c == 's' || c == 'S') {
      const size_t arg = next++;
      if (arg < args.size() && !starPrecision) {
        Bounds chars{0, std::nullopt};
        if (const auto m = memoryAt(context, args[arg]); m && m->object) {
          // The element size of the argument is the character size.
          const ir::Node* source = u.literal(m->object);
          const StringFact* f = context.state().strings.find(m->object);
          const long long size = source ? literalFact(*source).width
                                 : f    ? std::max<long long>(1, f->width)
                                        : 1;
          chars = lengthAt(context, *m, size).chars;
        }
        least = chars.lo.value_or(0);
        most = chars.hi;
        if (precision) {
          least = std::min(least, *precision);
          most = most ? std::min(*most, *precision) : *precision;
        } else {
          out.strings.push_back(arg);
        }
      }
    } else if (std::string("diouxXp").find(c) != std::string::npos) {
      least = precision && *precision == 0 ? 0 : 1;
      if (next < args.size()) {
        const Bounds b = boundsOf(context, args[next]);
        if (b.lo && b.hi) {
          const auto digits = [&](long long v) {
            return static_cast<long long>(std::to_string(v).size());
          };
          most = c == 'd' || c == 'i' || c == 'u'
                     ? std::optional<long long>(std::max(digits(*b.lo), digits(*b.hi)))
                     : std::nullopt;
          if (b.exact() && (c == 'd' || c == 'i' || (c == 'u' && *b.lo >= 0)) && !precision)
            least = *most;
        }
      }
      if (precision) {
        least = std::max(least, *precision);
        if (most)
          most = std::max(*most, *precision);
      }
      ++next;
    } else if (c == 'n') {
      most = 0;
      ++next;
    } else {
      least = 1;
      ++next;
    }
    if (starWidth || (starPrecision && c != 's'))
      most.reset();
    if (width) {
      least = std::max(least, *width);
      if (most)
        most = std::max(*most, *width);
    }
    lo += least;
    hi = combine("+", hi, most);
  }
  out.chars = {lo, hi};
  return out;
}

} // namespace kagami::engine
