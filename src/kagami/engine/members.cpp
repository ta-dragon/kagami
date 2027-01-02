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

/// The member or variable `n` names, or -1.
int entityOf(const ir::Node* n) {
  n = bare(n);
  if (!n || (n->kind != K::MemberRef && n->kind != K::DeclRef))
    return -1;
  return n->declId;
}

std::string lowered(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

/// A function that hands out, or stores, data from outside the program.
bool reads(const std::string& name) {
  for (const char* other : {"thread", "spread", "ready", "already"}) {
    if (name.find(other) != std::string::npos)
      return false;
  }
  for (const char* part : {"read", "ntoh", "scanf", "get_bits", "getbits", "get_byte", "getbyte",
                           "get_be", "get_le", "get_u8", "get_u16", "get_u32"}) {
    if (name.find(part) != std::string::npos)
      return true;
  }
  // `get2`, `get32`: a value of so many bytes or bits.
  if (name.size() > 3 && name.compare(0, 3, "get") == 0 &&
      name.find_first_not_of("0123456789", 3) == std::string::npos)
    return true;
  static const char* const exact[] = {"recv",   "recvfrom", "getc",    "fgetc",
                                      "getw",   "atoi",     "atol",    "atoll",
                                      "strtol", "strtoul",  "strtoll", "strtoull"};
  return std::find(std::begin(exact), std::end(exact), name) != std::end(exact);
}

constexpr long long kAny = 1LL << 31;

/// `get_bits(gb, 3)`, `read_int_log(bs, 4, "n")`: the most so many bits hold;
/// -1 when the call does not say.
long long countedBits(const ir::Node& call) {
  const std::string name = lowered(calleeOf(call));
  if (name.find("bit") == std::string::npos && name.find("read_int") == std::string::npos &&
      name.find("read_log") == std::string::npos)
    return -1;
  for (size_t i = call.kids.size(); i-- > 1;) {
    if (const auto n = constant(call.kids[i]); n && *n > 0 && *n <= 32)
      return *n < 31 ? (1LL << *n) - 1 : kAny;
  }
  return -1;
}

/// What the result of a reading call is at most: `get_bits(gb, 3)`,
/// `read_u16(s)`. A plain `read`, `fread` or `recv` answers how much it read,
/// which the request bounds.
long long mostRead(const ir::Node& call) {
  const std::string name = lowered(calleeOf(call));
  if (!reads(name)) {
    // `rb32(s)`, `rl16(p)`: the order of the bytes and how many.
    const int width = readerWidth(calleeOf(call));
    return width < 16 ? -1 : width < 31 ? (1LL << width) - 1 : kAny;
  }
  const bool counted =
      name.find("bit") != std::string::npos || name.find("read_int") != std::string::npos;
  if (const long long most = countedBits(call); most >= 0)
    return most;
  const bool value =
      counted || name.find_first_of("123468") != std::string::npos ||
      name.find("byte") != std::string::npos || name.find("ntoh") != std::string::npos ||
      name.find("get") != std::string::npos || name.find("ato") == 0 || name.find("strto") == 0;
  if (!value)
    return -1;
  const unsigned width = call.type ? call.type->bitWidth : 0;
  if (name.find("u8") != std::string::npos || name.find("byte") != std::string::npos || width == 8)
    return 255;
  if (name.find("16") != std::string::npos || width == 16)
    return 65535;
  return kAny;
}

bool byteType(const ir::Type* t) { return t && t->bitWidth == 8 && !t->isSigned; }

using Assigned = std::map<int, std::vector<const ir::Node*>>;

/// Functions of the unit whose result, or what they store through a pointer
/// parameter, is a number read from outside: by name, the largest it may be.
struct Readers {
  std::map<std::string, long long> results;
  std::set<std::string> stores;
};

/// The largest value `n` may have when it holds what was read from outside
/// with no test since (`tested`); -1 when it is not such a value.
long long reachOf(const ir::Node* n, const Assigned& locals, const std::set<int>& tested,
                  const Readers& readers, int depth = 0) {
  if (!n || depth > 5)
    return -1;
  if ((n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
    return reachOf(n->kids.front(), locals, tested, readers, depth);
  if (n->kind == K::Cast && !n->kids.empty()) {
    const long long inner = reachOf(n->kids.back(), locals, tested, readers, depth);
    return byteType(n->type) ? std::min<long long>(inner, 255) : inner;
  }
  const auto of = [&](const ir::Node* k) { return reachOf(k, locals, tested, readers, depth + 1); };
  switch (n->kind) {
  case K::Call: {
    const auto own = readers.results.find(calleeOf(*n));
    if (own == readers.results.end())
      return mostRead(*n);
    // A reader of so many bits is told how many where it is called.
    for (size_t i = n->kids.size(); i-- > 1;) {
      if (const auto bits = constant(n->kids[i]); bits && *bits > 0 && *bits < 31)
        return std::min(own->second, (1LL << *bits) - 1);
    }
    return own->second;
  }
  case K::ArraySubscript: {
    // `p[3]`, a byte of a buffer. `perm[i]` is rather a table.
    if (n->kids.size() != 2 || !byteType(n->type) || !constant(n->kids[1]))
      return -1;
    const ir::Node* base = bare(n->kids.front());
    return base && base->type && base->type->isPointer ? 255 : -1;
  }
  case K::Unary:
    return n->opSpelling == "*" && byteType(n->type) ? 255 : -1;
  case K::DeclRef: {
    const auto it = locals.find(n->declId);
    if (it == locals.end() || tested.count(n->declId))
      return -1;
    long long most = -1;
    for (const ir::Node* value : it->second)
      most = std::max(most, of(value));
    return most;
  }
  case K::Conditional:
    return n->kids.size() == 3 ? std::max(of(n->kids[1]), of(n->kids[2])) : -1;
  case K::Binary: {
    if (n->kids.size() != 2)
      return -1;
    const std::string& op = n->opSpelling;
    if (op == "=")
      return of(n->kids[1]);
    const auto a = constant(n->kids[0]), b = constant(n->kids[1]);
    const long long left = of(n->kids[0]), right = of(n->kids[1]);
    const long long most = std::max(left, right);
    if (most < 0)
      return -1;
    if (op == "&")
      return a ? std::min(*a, most) : b ? std::min(*b, most) : most;
    if (op == "%")
      return b && *b > 0 ? std::min(*b - 1, most) : -1;
    if (op == ">>")
      return b && *b >= 0 && *b < 32 && left >= 0 ? left >> *b : -1;
    if (op == "<<")
      return b && *b >= 0 && *b < 31 && left >= 0 ? std::min(kAny, left << *b) : -1;
    if (op == "|" || op == "^")
      return most;
    if (op == "+")
      return std::min(kAny, std::max(left, 0LL) + std::max(right, 0LL));
    if (op == "-")
      return left;
    return -1;
  }
  default:
    return -1;
  }
}

/// `n = ...` of the locals of `function` (parameters have no entry).
Assigned assignments(const ir::Node& function) {
  Assigned out;
  each(function, [&](const ir::Node& n) {
    if (n.kind == K::Var && n.declId >= 0) {
      auto& values = out[n.declId];
      if (!n.kids.empty())
        values.push_back(n.kids.back());
    }
    if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2) {
      const ir::Node* to = bare(n.kids[0]);
      if (to && to->kind == K::DeclRef && out.count(to->declId))
        out[to->declId].push_back(n.kids[1]);
    }
  });
  return out;
}

/// The value of a constant: a literal, an enumerator, `sizeof a / sizeof *a`.
std::optional<long long> valueOf(const ir::TranslationUnit& tu, const ir::Node* n) {
  n = bare(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::DeclRef && tu.arena && n->refId >= 0) {
    const ir::Node* d = tu.arena->node(n->refId);
    return d && d->kind == K::EnumConstant ? d->intValue : std::nullopt;
  }
  if (n->kind == K::Binary && n->opSpelling == "/" && n->kids.size() == 2) {
    const auto a = constant(n->kids[0]), b = constant(n->kids[1]);
    return a && b && *b ? std::optional<long long>(*a / *b) : std::nullopt;
  }
  return constant(n);
}

/// `loop` steps `decl`: `i++`, `i += k`.
bool steps(const ir::Node& loop, int decl) {
  bool found = false;
  each(loop, [&](const ir::Node& n) {
    const bool step = (n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--")) ||
                      (n.kind == K::Binary && (n.opSpelling == "+=" || n.opSpelling == "-="));
    found = found || (step && !n.kids.empty() && entityOf(n.kids[0]) == decl);
  });
  return found;
}

/// The comparisons of loop conditions that only count: `i < n`, `i` stepped
/// in the loop.
std::set<const ir::Node*> countingTests(const ir::Node& function) {
  std::set<const ir::Node*> out;
  each(function, [&](const ir::Node& loop) {
    const ir::Node* cond = nullptr;
    if (loop.kind == K::While && loop.kids.size() == 2) {
      cond = loop.kids[0];
    } else if (loop.kind == K::DoWhile && loop.kids.size() == 2) {
      cond = loop.kids[1];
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
    if (!cond)
      return;
    each(*cond, [&](const ir::Node& n) {
      if (n.kind != K::Binary || n.kids.size() != 2)
        return;
      for (int i = 0; i < 2; ++i) {
        const ir::Node* counter = bare(n.kids[i]);
        if (counter && counter->kind == K::DeclRef && steps(loop, counter->declId))
          out.insert(&n);
      }
    });
  });
  return out;
}

bool ordered(const std::string& op) { return op == "<" || op == "<=" || op == ">" || op == ">="; }

/// A function that a value is given to so as to have it checked or limited.
bool checks(const std::string& name) {
  const std::string low = lowered(name);
  for (const char* part : {"assert", "check", "valid", "bound", "clip", "clamp", "limit", "min"}) {
    if (low.find(part) != std::string::npos)
      return true;
  }
  return false;
}

/// The members and variables `function` compares in a way that may bound them:
/// the count of a loop (`i < n`) does not.
std::set<int> testedIn(const ir::TranslationUnit& tu, const ir::Node& function) {
  std::set<int> out;
  const std::set<const ir::Node*> counting = countingTests(function);
  const auto mentioned = [&](const ir::Node& k) {
    each(k, [&](const ir::Node& x) {
      if ((x.kind == K::DeclRef || x.kind == K::MemberRef) && x.declId >= 0)
        out.insert(x.declId);
    });
  };
  each(function, [&](const ir::Node& n) {
    if (n.kind == K::Binary && n.kids.size() == 2) {
      const auto a = valueOf(tu, n.kids[0]), b = valueOf(tu, n.kids[1]);
      // `n == 4` rules a value out as `n < 4` does; `n != 0` does not.
      const bool equal =
          (n.opSpelling == "==" || n.opSpelling == "!=") && ((a && *a > 0) || (b && *b > 0));
      if (equal || (ordered(n.opSpelling) && !counting.count(&n))) {
        mentioned(*n.kids[0]);
        mentioned(*n.kids[1]);
      }
      return;
    }
    if (n.kind == K::Switch && !n.kids.empty())
      mentioned(*n.kids[0]);
    if (n.kind == K::Call && checks(calleeOf(n))) {
      for (size_t i = 1; i < n.kids.size(); ++i)
        mentioned(*n.kids[i]);
    }
  });
  return out;
}

} // namespace

namespace {

/// What the bodies say: `return p[0] << 8 | p[1];`, `*out = read_u16(s);`.
/// Values of more than a byte only; a byte is an index often enough.
Readers readersOf(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions) {
  Readers out;
  // A reader of readers needs a second look.
  for (int level = 0; level < 3; ++level) {
    const size_t before = out.results.size() + out.stores.size();
    for (const ir::Node* fn : functions) {
      if (!fn || fn->isSystemHeader)
        continue;
      std::set<int> parameters;
      for (const ir::Node* k : fn->kids) {
        if (k && k->kind == K::ParmVar)
          parameters.insert(k->declId);
      }
      const Assigned locals = assignments(*fn);
      const std::set<int> tested = testedIn(tu, *fn);
      each(*fn, [&](const ir::Node& n) {
        if (n.kind == K::Return && n.kids.size() == 1 && n.kids.front()) {
          const long long most = reachOf(n.kids.front(), locals, tested, out);
          if (most > 255 && !(n.kids.front()->type && n.kids.front()->type->isPointer))
            out.results[fn->name] = std::max(out.results[fn->name], most);
        }
        if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2) {
          const ir::Node* to = bare(n.kids[0]);
          if (to && to->kind == K::Unary && to->opSpelling == "*" && !to->kids.empty()) {
            const ir::Node* base = bare(to->kids.front());
            if (base && base->kind == K::DeclRef && parameters.count(base->declId) &&
                reachOf(n.kids[1], locals, tested, out) > 255)
              out.stores.insert(fn->name);
          }
        }
      });
    }
    if (out.results.size() + out.stores.size() == before)
      break;
  }
  return out;
}

} // namespace

std::map<int, IndexFact> indexFacts(const ir::TranslationUnit& tu,
                                    const std::vector<ir::Node*>& functions) {
  std::map<int, IndexFact> out;
  const Readers readers = readersOf(tu, functions);
  for (const ir::Node* fn : functions) {
    if (!fn || fn->isSystemHeader)
      continue;
    const Assigned locals = assignments(*fn);
    const std::set<int> tested = testedIn(tu, *fn);
    for (const int decl : tested)
      out[decl].tested = true;
    const auto set = [&](int decl, long long reach, unsigned line) {
      if (decl < 0 || reach < 0)
        return;
      IndexFact& f = out[decl];
      if (reach > f.read) {
        f.read = reach;
        f.readAt = line;
      }
    };
    each(*fn, [&](const ir::Node& n) {
      if (n.kind == K::Binary && n.kids.size() == 2 && n.opSpelling == "&&") {
        // `i < n && i < K`
        for (int i = 0; i < 2; ++i) {
          const ir::Node* open = bare(n.kids[i]);
          const ir::Node* fixed = bare(n.kids[1 - i]);
          if (!open || !fixed || open->kind != K::Binary || fixed->kind != K::Binary ||
              open->opSpelling != "<" || fixed->opSpelling != "<" || open->kids.size() != 2 ||
              fixed->kids.size() != 2)
            continue;
          const int counter = entityOf(open->kids[0]);
          const int bound = entityOf(open->kids[1]);
          const auto k = valueOf(tu, fixed->kids[1]);
          if (counter >= 0 && bound >= 0 && k && *k > 1 && entityOf(fixed->kids[0]) == counter)
            out[bound].clamped.emplace(*k, n.loc.line);
        }
        return;
      }
      if (n.kind == K::Call) {
        const std::string name = lowered(calleeOf(n));
        if (!reads(name) && name.find("memcpy") == std::string::npos &&
            !readers.stores.count(calleeOf(n)))
          return;
        for (size_t i = 1; i < n.kids.size(); ++i) {
          const ir::Node* a = bare(n.kids[i]);
          if (a && a->kind == K::Unary && a->opSpelling == "&" && !a->kids.empty())
            set(entityOf(a->kids[0]), kAny, n.loc.line);
        }
        return;
      }
      if (n.kids.empty())
        return;
      const ir::Node* to = bare(n.kids[0]);
      if (n.kind != K::Binary || n.opSpelling != "=" || n.kids.size() != 2 || !to ||
          (to->kind != K::MemberRef && to->kind != K::DeclRef))
        return;
      set(to->declId, reachOf(n.kids[1], locals, tested, readers), n.loc.line);
    });
  }
  return out;
}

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

bool Members::counts(int member) const {
  return std::any_of(sizes_.begin(), sizes_.end(),
                     [&](const auto& s) { return s.second.count->declId == member; });
}

const Members::Size* Members::sizeOf(int pointer) const {
  const auto it = sizes_.find(pointer);
  return it == sizes_.end() ? nullptr : &it->second;
}

Value Engine::countAt(const State& st, RegionId region, const std::string& name,
                      const std::vector<int>& refs, const ir::Type* type) {
  std::vector<Value> at = {Value::address(region),
                           Value::integer(st.writes, midend::IntType{64, true, false})};
  for (const int decl : refs) {
    const RegionId variable = u_.region(RegionKind::Local, 0, decl);
    const Value* v = st.store.find(variable);
    at.push_back(v ? *v : Value::address(variable));
  }
  return Value::sym(u_.intern(name, std::move(at), midend::intTypeOf(type)));
}

void Engine::sizeMember(State& st, const Place& field, const Value& pointer) {
  const Region r = u_.get(field.region);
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
  Value count;
  if (u_.get(at).weak) {
    // `a[id].entries` of an unknown `id`: the number is the one read as the
    // same text, `a[id].number` (Engine::load).
    const size_t member = field.name.find_last_of(".>");
    if (member == std::string::npos)
      return;
    count = countAt(st, at, field.name.substr(0, member + 1) + size->count->name, field.refs,
                    size->count->type);
  } else {
    if (!st.store.find(at) && unwritten(st, at))
      return;
    Place place;
    place.region = at;
    place.type = size->count->type;
    place.name = size->count->name;
    count = load(st, place, size->count);
  }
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
