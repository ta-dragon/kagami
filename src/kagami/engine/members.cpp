// src/kagami/engine/members.cpp — T-96. A pointer member and the member that
// holds its number of elements, from the allocations of the unit. Every other
// write of either one that the unit has must keep the two together; writes in
// other units are not seen, so this is what the code means, not a proof.

#include "engine/members.h"

#include "engine/engine_impl.h"
#include "engine/link.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <set>

namespace kagami::engine {

namespace {

using K = ir::Node::Kind;

void each(const ir::Node& n, const std::function<void(const ir::Node&)>& visit) {
  visit(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      each(*k, visit);
  }
}

/// Under parentheses, conversions and the wrappers clang adds.
const ir::Node* bare(const ir::Node* n) {
  while (n) {
    if ((n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
      n = n->kids.front();
    else if (n->kind == K::Cast && !n->kids.empty())
      n = n->kids.back();
    else
      break;
  }
  return n;
}

/// The same text for two expressions that name the same object; "" when unknown.
std::string keyOf(const ir::Node* n) {
  n = bare(n);
  if (!n)
    return {};
  if (n->kind == K::DeclRef)
    return n->declId >= 0 ? "d" + std::to_string(n->declId) : std::string();
  if (n->kind == K::IntegerLiteral)
    return n->intValue ? std::to_string(*n->intValue) : std::string();
  if (n->kids.empty())
    return {};
  const std::string base = keyOf(n->kids.front());
  if (base.empty())
    return {};
  if (n->kind == K::MemberRef)
    return base + ".f" + std::to_string(n->declId);
  if (n->kind == K::ArraySubscript && n->kids.size() == 2) {
    const std::string index = keyOf(n->kids[1]);
    return index.empty() ? std::string() : base + "[" + index + "]";
  }
  if (n->kind == K::Unary && n->opSpelling == "*")
    return "*" + base;
  if (n->kind == K::Unary && n->opSpelling == "&")
    return "&" + base;
  return {};
}

const ir::Node* member(const ir::Node* n) {
  n = bare(n);
  return n && n->kind == K::MemberRef && n->declId >= 0 && !n->kids.empty() ? n : nullptr;
}

std::optional<long long> constant(const ir::Node* n) {
  n = bare(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::IntegerLiteral)
    return n->intValue;
  if (n->kind == K::SizeOf)
    return n->sizeValue;
  return std::nullopt;
}

std::string calleeOf(const ir::Node& call) {
  const ir::Node* f = call.kids.empty() ? nullptr : bare(call.kids.front());
  return f ? f->name : std::string();
}

/// `count * element` bytes allocated; `element` 0: `count` is in bytes.
struct Block {
  const ir::Node* count = nullptr;
  long long element = 0;
};

std::optional<Block> productOf(const ir::Node* bytes) {
  const ir::Node* n = bare(bytes);
  if (!n)
    return std::nullopt;
  if (n->kind == K::Binary && n->opSpelling == "*" && n->kids.size() == 2) {
    for (int i = 0; i < 2; ++i) {
      if (const auto size = constant(n->kids[i]); size && *size > 0)
        return Block{n->kids[1 - i], *size};
    }
    return std::nullopt;
  }
  return Block{n, 0};
}

/// The block an allocating call makes. Allocators are told by their names:
/// projects have their own (`av_calloc`, `gf_realloc`, `yyalloc`).
std::optional<Block> blockOf(const ir::Node* n) {
  n = bare(n);
  if (!n || n->kind != K::Call || n->kids.size() < 2)
    return std::nullopt;
  std::string name = calleeOf(*n);
  std::transform(name.begin(), name.end(), name.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (name.find("alloc") == std::string::npos || name.find("free") != std::string::npos)
    return std::nullopt;
  const size_t args = n->kids.size() - 1;
  const bool again = name.find("realloc") != std::string::npos;
  const bool counted =
      name.find("calloc") != std::string::npos || name.find("array") != std::string::npos;
  if (again && args == 2)
    return productOf(n->kids[2]);
  if ((again && args == 3) || (counted && args == 2)) {
    const size_t first = args == 3 ? 2 : 1;
    if (const auto size = constant(n->kids[first + 1]); size && *size > 0)
      return Block{n->kids[first], *size};
    if (const auto size = constant(n->kids[first]); size && *size > 0)
      return Block{n->kids[first + 1], *size};
    return std::nullopt;
  }
  if (!counted && args == 1)
    return productOf(n->kids[1]);
  return std::nullopt;
}

bool releases(const std::string& name) {
  return name.find("free") != std::string::npos || name.find("Free") != std::string::npos;
}

/// A pointer member paired with a count at one allocation.
struct Pairing {
  int count = -1;
  const ir::Node* ref = nullptr;
  long long element = 0, extra = 0;
};

struct Field {
  std::optional<Pairing> pairing;
  std::string from;
  std::string name, record; ///< of the pointer member
  bool broken = false;      ///< set from something else, or its address is taken
};

long long pointeeOf(const ir::Node& pointer) {
  const ir::Type* t = pointer.type;
  if (!t || !t->pointee)
    return 0;
  return static_cast<long long>(t->pointee->sizeBytes);
}

/// The record a pointer (or `&record`) argument points to, or "".
std::string recordOf(const ir::Node* n) {
  n = bare(n);
  if (!n || !n->type)
    return {};
  const ir::Type* t = n->type->isPointer ? n->type->pointee : nullptr;
  if (!t || t->canonicalKind != ir::Type::Kind::Record)
    return {};
  return t->spelling.rfind("const ", 0) == 0 ? t->spelling.substr(6) : t->spelling;
}

} // namespace

std::set<std::string> memberWrites(const std::vector<ir::Node*>& functions) {
  std::set<std::string> out;
  for (const ir::Node* fn : functions) {
    if (!fn)
      continue;
    each(*fn, [&](const ir::Node& n) {
      if (n.kind == K::Call && n.kids.size() >= 3) {
        // The argument a copy or a read from outside writes to.
        const std::string name = calleeOf(n);
        const bool zero = name.find("memset") != std::string::npos && constant(n.kids[2]) == 0;
        size_t to = 0;
        if (name.find("memcpy") != std::string::npos || name.find("memmove") != std::string::npos ||
            name.find("memset") != std::string::npos || name.find("fread") != std::string::npos)
          to = 1;
        else if (name == "read" || name == "recv" || name == "recvfrom")
          to = 2;
        if (to && !zero && to < n.kids.size()) {
          if (const std::string record = recordOf(n.kids[to]); !record.empty())
            out.insert("*" + record);
        }
        return;
      }
      const bool step = n.kind == K::Unary &&
                        (n.opSpelling == "++" || n.opSpelling == "--" || n.opSpelling == "&");
      const bool assign = n.kind == K::Binary && isAssignOp(n.opSpelling);
      if ((step || assign) && !n.kids.empty()) {
        if (const ir::Node* m = member(n.kids[0]))
          out.insert(m->name);
      }
    });
  }
  return out;
}

std::set<std::string> Members::paired(const std::vector<ir::Node*>& functions) {
  std::set<std::string> out;
  for (const auto& [pointer, names] : Members(functions).names_) {
    (void)pointer;
    out.insert(names.first);
    out.insert(names.second);
  }
  return out;
}

Members::Members(const std::vector<ir::Node*>& functions, const LinkIndex* link, size_t unit) {
  if (link && !link->closed())
    return;
  std::map<int, Field> fields;
  /// Count member → the pointer members it may stand for.
  std::map<int, std::set<int>> counted;
  /// (function, count member) where the member is written, and not to 0.
  std::vector<std::pair<const ir::Node*, int>> written;
  /// (function, pointer member) where a block is made, dropped or released.
  std::set<std::pair<const ir::Node*, int>> moved;
  std::set<int> exposed; ///< members whose address is taken

  for (const ir::Node* fn : functions) {
    if (!fn)
      continue;
    // `n = ...` of locals and parameters, and `base->m = n`.
    std::map<int, std::vector<const ir::Node*>> assigned;
    std::map<std::pair<std::string, int>, const ir::Node*> holds; ///< (base, variable) → member
    each(*fn, [&](const ir::Node& n) {
      if (n.kind == K::Var && n.declId >= 0 && !n.kids.empty())
        assigned[n.declId].push_back(n.kids.back());
      if (n.kind != K::Binary || n.opSpelling != "=" || n.kids.size() != 2)
        return;
      const ir::Node* to = bare(n.kids[0]);
      if (to && to->kind == K::DeclRef && to->declId >= 0)
        assigned[to->declId].push_back(n.kids[1]);
      const ir::Node* m = member(to);
      const ir::Node* value = bare(n.kids[1]);
      if (m && value && value->kind == K::DeclRef && value->declId >= 0)
        holds.emplace(std::make_pair(keyOf(m->kids[0]), value->declId), m);
    });

    const auto pair = [&](const ir::Node& pointer, const Block& block) -> std::optional<Pairing> {
      const long long size = pointeeOf(pointer);
      if (size <= 0 || (block.element ? block.element != size : size != 1))
        return std::nullopt;
      const std::string base = keyOf(pointer.kids[0]);
      if (base.empty())
        return std::nullopt;
      const ir::Node* count = bare(block.count);
      Pairing out;
      out.element = size;
      if (count && count->kind == K::Binary && count->opSpelling == "+" &&
          count->kids.size() == 2) {
        const auto k = constant(count->kids[1]);
        if (!k || *k < 0)
          return std::nullopt;
        out.extra = *k;
        count = bare(count->kids[0]);
      }
      const ir::Node* m = member(count);
      if (m && keyOf(m->kids[0]) != base)
        m = nullptr;
      if (!m && count && count->kind == K::DeclRef) {
        const auto it = holds.find({base, count->declId});
        if (it != holds.end())
          m = it->second;
      }
      if (!m || m->declId == pointer.declId || !m->type || !midend::intTypeOf(m->type))
        return std::nullopt;
      out.count = m->declId;
      out.ref = m;
      return out;
    };

    const auto note = [&](const ir::Node& pointer, const std::optional<Pairing>& p) {
      Field& f = fields[pointer.declId];
      moved.emplace(fn, pointer.declId);
      if (!p) {
        f.broken = true;
      } else if (!f.pairing) {
        f.name = pointer.name;
        f.record = recordOf(pointer.kids[0]);
        if (f.record.empty() && pointer.kids[0]->type)
          f.record = pointer.kids[0]->type->spelling;
        f.pairing = p;
        f.from = fn->name;
        counted[p->count].insert(pointer.declId);
      } else if (f.pairing->count != p->count || f.pairing->element != p->element) {
        f.broken = true;
      } else {
        f.pairing->extra = std::min(f.pairing->extra, p->extra);
      }
    };

    each(*fn, [&](const ir::Node& n) {
      if (n.kind == K::Unary && n.opSpelling == "&" && !n.kids.empty()) {
        if (const ir::Node* m = member(n.kids[0]))
          exposed.insert(m->declId);
      }
      if (n.kind == K::Call) {
        // `free(s->p)`, `av_freep(&s->p)`
        const bool release = releases(calleeOf(n));
        for (size_t i = 1; release && i < n.kids.size(); ++i) {
          const ir::Node* a = bare(n.kids[i]);
          if (a && a->kind == K::Unary && a->opSpelling == "&" && !a->kids.empty())
            a = a->kids[0];
          if (const ir::Node* m = member(a)) {
            moved.emplace(fn, m->declId);
            exposed.erase(m->declId);
          }
        }
        return;
      }
      const bool step = n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--");
      const bool assign = n.kind == K::Binary && isAssignOp(n.opSpelling);
      if (!(step || assign) || n.kids.empty())
        return;
      const ir::Node* m = member(n.kids[0]);
      if (!m)
        return;
      const ir::Node* value = assign && n.kids.size() == 2 ? n.kids[1] : nullptr;
      const bool plain = assign && n.opSpelling == "=";
      if (m->type && m->type->isPointer) {
        if (!plain) {
          fields[m->declId].broken = fields[m->declId].broken || !step;
          return;
        }
        const ir::Node* v = bare(value);
        if (!v || v->kind == K::NullLiteral || constant(v) == 0) {
          moved.emplace(fn, m->declId);
          return;
        }
        if (const auto block = blockOf(v)) {
          note(*m, pair(*m, *block));
          return;
        }
        // `p = realloc(s->p, n); if (p) s->p = p;`
        if (v->kind == K::DeclRef) {
          const auto it = assigned.find(v->declId);
          if (it != assigned.end() && it->second.size() == 1) {
            if (const auto block = blockOf(it->second.front())) {
              note(*m, pair(*m, *block));
              return;
            }
          }
        }
        note(*m, std::nullopt);
        return;
      }
      if (!(plain && constant(value) == 0))
        written.emplace_back(fn, m->declId);
    });
  }

  // A count written where its block stays as it is counts something else.
  for (const auto& [fn, count] : written) {
    const auto it = counted.find(count);
    if (it == counted.end())
      continue;
    for (const int pointer : it->second) {
      if (!moved.count({fn, pointer}))
        fields[pointer].broken = true;
    }
  }
  const std::set<std::string> here = memberWrites(functions);
  for (const auto& [id, f] : fields) {
    if (f.broken || !f.pairing || exposed.count(id) || exposed.count(f.pairing->count))
      continue;
    // A record filled from bytes holds whatever they say.
    const std::string record = "*" + f.record;
    const std::string& count = f.pairing->ref->name;
    if (here.count(record) ||
        (link && (link->writtenByOthers(record, unit) || link->writtenByOthers(f.name, unit) ||
                  link->writtenByOthers(count, unit))))
      continue;
    sizes_[id] = {f.pairing->ref, f.pairing->element, f.pairing->extra, f.from};
    names_[id] = {f.name, count};
  }
}

const Members::Size* Members::sizeOf(int pointer) const {
  const auto it = sizes_.find(pointer);
  return it == sizes_.end() ? nullptr : &it->second;
}

void Engine::sizeMember(State& st, RegionId field, const Value& pointer) {
  const Region r = u_.get(field);
  if (r.kind != RegionKind::Field || !pointer.isSym())
    return;
  const Members::Size* size = options_.members->sizeOf(r.key);
  if (!size)
    return;
  const RegionId block = u_.pointeeOf(pointer.id);
  if (!block || u_.rootKind(block) != RegionKind::Pointee)
    return;
  if (const Object* o = st.objects.find(block); o && o->size)
    return;
  const RegionId at = u_.region(RegionKind::Field, r.parent, size->count->declId);
  if (!st.store.find(at) && unwritten(st, at))
    return;
  Place place;
  place.region = at;
  place.type = size->count->type;
  place.name = size->count->name;
  Value count = load(st, place, size->count);
  if (size->extra)
    count =
        arithmetic(st, "+", count, Value::integer(size->extra, midend::IntType{32, true, false}),
                   size->count->type);
  st.objects[block].size = {count,
                            Value::integer(size->element, midend::IntType{64, false, false})};
  u_.setSizeSource(block, "'" + size->count->name + "' counts its elements, as allocated in " +
                              size->from);
}

} // namespace kagami::engine
