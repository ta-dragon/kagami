// src/kagami/checkers/index_checks.cpp — T-102.

#include "checkers/index_checks.h"

#include "checkers/flow_util.h"
#include "checkers/path_values.h" // textOf
#include "ir/ir_dump.h"           // collectFunctions
#include "midend/int_type.h"

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <set>
#include <string>
#include <unordered_map>

namespace kagami::checkers {

namespace {

using K = ir::Node::Kind;
using flow::strip;
using flow::stripCasts;

bool oneOf(const std::string& name, std::initializer_list<const char*> names) {
  return std::any_of(names.begin(), names.end(), [&](const char* n) { return name == n; });
}

std::string calleeOf(const ir::Node* n) {
  n = stripCasts(n);
  if (!n || n->kind != K::Call || n->kids.empty())
    return "";
  const ir::Node* f = stripCasts(n->kids[0]);
  return f && f->kind == K::DeclRef ? f->name : "";
}

const ir::Node* argumentOf(const ir::Node& call, size_t i) {
  return i + 1 < call.kids.size() ? call.kids[i + 1] : nullptr;
}

std::optional<long long> literalOf(const ir::Node* n) {
  n = stripCasts(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::IntegerLiteral || n->kind == K::CharacterLiteral)
    return n->intValue;
  if (n->kind == K::SizeOf)
    return n->sizeValue;
  if (n->kind == K::Unary && n->opSpelling == "-" && n->kids.size() == 1) {
    if (const auto v = literalOf(n->kids[0]))
      return -*v;
  }
  if (n->kind == K::Binary && n->kids.size() == 2) {
    const auto a = literalOf(n->kids[0]), b = literalOf(n->kids[1]);
    if (a && b && (n->opSpelling == "-" || n->opSpelling == "+") && *a < 1000000 && *b < 1000000)
      return n->opSpelling == "-" ? *a - *b : *a + *b;
  }
  return std::nullopt;
}

int declOf(const ir::Node* n) {
  n = stripCasts(n);
  return n && n->kind == K::DeclRef ? n->declId : -1;
}

std::string keyOf(const ir::Node* n) {
  n = stripCasts(n);
  return n ? flow::exprKey(*n) : std::string();
}

bool isOrderTest(const std::string& op) {
  return op == "<" || op == ">" || op == "<=" || op == ">=";
}

std::string mirrored(std::string op) {
  if (!op.empty() && (op[0] == '<' || op[0] == '>'))
    op[0] = op[0] == '<' ? '>' : '<';
  return op;
}

std::string negated(const std::string& op) {
  return op == "<"    ? ">="
         : op == ">=" ? "<"
         : op == ">"  ? "<="
         : op == "<=" ? ">"
         : op == "==" ? "!="
                      : "==";
}

bool isLoop(const ir::Node& n) {
  return n.kind == K::While || n.kind == K::For || n.kind == K::DoWhile || n.kind == K::ForRange;
}

bool leaves(const ir::Node& n) {
  return flow::any(n, [](const ir::Node& k) {
    return k.kind == K::Return || k.kind == K::Break || k.kind == K::Goto ||
           k.kind == K::Continue || (k.kind == K::Call && oneOf(calleeOf(&k), {"exit", "abort"}));
  });
}

/// The byte width of an integer value, 0 when it is none.
long long integerWidth(const ir::Type* t) {
  if (!t || t->isPointer || t->arraySize || !t->sizeBytes)
    return 0;
  return static_cast<long long>(t->sizeBytes);
}

bool isCharacterElement(const ir::Type* t) { return integerWidth(t) == 1; }

// --- one function ------------------------------------------------------------

struct Condition {
  const ir::Node* expr = nullptr;
  const ir::Node* owner = nullptr; ///< the statement or operator that tests it
};

/// An assignment, a step, an address taken or a declaration with a value.
struct Write {
  const ir::Node* node = nullptr;
  const ir::Node* value = nullptr; ///< what is stored, when that is one expression
};

class Body {
 public:
  explicit Body(const ir::Node& fn) : fn(fn) {
    number(fn, nullptr);
    for (const ir::Node* k : fn.kids) {
      if (k && k->kind == K::ParmVar)
        parameters.insert(k->declId);
    }
  }

  const ir::Node& fn;
  std::vector<const ir::Node*> nodes; ///< pre-order
  std::vector<Condition> conditions;
  std::set<int> parameters;

  int at(const ir::Node& n) const {
    const auto it = position_.find(&n);
    return it == position_.end() ? -1 : it->second.first;
  }
  bool contains(const ir::Node& outer, const ir::Node& inner) const {
    const auto o = position_.find(&outer);
    const int i = at(inner);
    return o != position_.end() && o->second.first <= i && i <= o->second.second;
  }
  const ir::Node* parent(const ir::Node& n) const {
    const auto it = parents_.find(&n);
    return it == parents_.end() ? nullptr : it->second;
  }
  /// The outermost loop around `n`, if any.
  const ir::Node* loopAround(const ir::Node& n) const {
    const ir::Node* out = nullptr;
    for (const ir::Node* p = parent(n); p; p = parent(*p)) {
      if (isLoop(*p))
        out = p;
    }
    return out;
  }

  /// Writes of the place spelled `key`, in source order.
  std::vector<Write> writes(const std::string& key) const {
    std::vector<Write> out;
    for (const ir::Node* n : nodes) {
      if (n->kind == K::Var && n->declId >= 0) {
        if (key == declKey(n->declId) && !n->kids.empty())
          out.push_back({n, n->kids.back()});
        continue;
      }
      if (n->kids.empty())
        continue;
      const bool assign = n->kind == K::Binary && flow::isAssignment(*n) && n->kids.size() == 2;
      const bool change = n->kind == K::Unary && oneOf(n->opSpelling, {"++", "--", "&"});
      if ((assign || change) && keyOf(n->kids[0]) == key)
        out.push_back({n, assign && n->opSpelling == "=" ? n->kids[1] : nullptr});
    }
    return out;
  }
  /// The key writes() uses for a declared variable.
  std::string declKey(int decl) const {
    const auto it = keys_.find(decl);
    return it == keys_.end() ? std::string() : it->second;
  }

 private:
  void number(const ir::Node& n, const ir::Node* parent) {
    const int here = static_cast<int>(nodes.size());
    nodes.push_back(&n);
    position_[&n] = {here, here};
    parents_[&n] = parent;
    if (n.kind == K::DeclRef && n.declId >= 0)
      keys_.try_emplace(n.declId, flow::exprKey(n));
    collectCondition(n);
    for (const ir::Node* k : n.kids) {
      if (k)
        number(*k, &n);
    }
    position_[&n].second = static_cast<int>(nodes.size()) - 1;
  }

  void collectCondition(const ir::Node& n) {
    const size_t size = n.kids.size();
    const ir::Node* c = nullptr;
    if (n.kind == K::If) {
      size_t skip = n.stringValue == "i" ? 1 : 0;
      while (skip < size && n.kids[skip] &&
             (n.kids[skip]->kind == K::DeclStmt || n.kids[skip]->kind == K::Var))
        ++skip;
      if (skip < size)
        c = n.kids[skip];
    } else if ((n.kind == K::While || n.kind == K::Switch) && size >= 2) {
      c = n.kids[size - 2];
    } else if (n.kind == K::DoWhile && size == 2) {
      c = n.kids[1];
    } else if (n.kind == K::Conditional && size == 3) {
      c = n.kids[0];
    } else if (n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||") && size == 2) {
      c = n.kids[0];
    } else if (n.kind == K::For && size >= 1) {
      const size_t parts = size - 1;
      std::string roles = n.stringValue;
      if (roles.size() != parts)
        roles = parts == 3 ? "icn" : "";
      for (size_t i = 0; i < parts && i < roles.size(); ++i) {
        if (roles[i] == 'c')
          c = n.kids[i];
      }
    }
    if (c)
      conditions.push_back({c, &n});
  }

  std::unordered_map<const ir::Node*, std::pair<int, int>> position_;
  std::unordered_map<const ir::Node*, const ir::Node*> parents_;
  std::unordered_map<int, std::string> keys_;
};

// --- values decoded from data ------------------------------------------------

/// Functions of the unit that return a number put together from bytes.
struct Decoders {
  std::set<int> decls;
};

/// `p[i]` or `*p` of unsigned bytes.
bool loadsByte(const ir::Node& e) {
  if (!(e.kind == K::ArraySubscript || (e.kind == K::Unary && e.opSpelling == "*")) ||
      e.kids.empty() || !isCharacterElement(e.type))
    return false;
  const ir::Node* from = stripCasts(e.kids[0]);
  if (from && from->kind == K::Binary && from->kids.size() == 2)
    from = stripCasts(from->kids[0]);
  // Through a pointer: a declared array holds what the program put there.
  const ir::Type* t = from ? from->type : nullptr;
  const ir::Type* to = t && t->isPointer ? t->pointee : nullptr;
  return to && (to->canonicalKind == ir::Type::Kind::UChar ||
                to->spelling.find("uint8") != std::string::npos ||
                to->spelling.find("unsigned char") != std::string::npos);
}

/// How many bytes the shifts of `e` put together: 0 when it is no such number.
long long composedBytes(const Body& body, const ir::Node& e, const Decoders& d) {
  long long out = 0;
  flow::walk(e, [&](const ir::Node& n) {
    if (n.kind != K::Binary || n.opSpelling != "<<" || n.kids.size() != 2 || !n.kids[0])
      return;
    const auto by = literalOf(n.kids[1]);
    if (!by || *by < 8 || *by % 8 != 0)
      return;
    long long operand = 0;
    flow::walk(*n.kids[0], [&](const ir::Node& k) {
      if (k.kind == K::Call) {
        const ir::Node* f = k.kids.empty() ? nullptr : stripCasts(k.kids[0]);
        if (f && f->kind == K::DeclRef && d.decls.count(f->declId) != 0)
          operand = std::max(operand, integerWidth(k.type));
      } else if (loadsByte(k)) {
        operand = std::max(operand, 1LL);
      } else if (k.kind == K::DeclRef) {
        // A temporary that holds one of the bytes.
        for (const Write& w : body.writes(flow::exprKey(k))) {
          const ir::Node* v = stripCasts(w.value);
          if (v && loadsByte(*v))
            operand = std::max(operand, 1LL);
        }
      }
    });
    if (operand)
      out = std::max(out, *by / 8 + operand);
  });
  return out;
}

bool byteOrderCall(const std::string& name) {
  return oneOf(name, {"ntohl", "ntohs", "le16toh", "le32toh", "le64toh", "be16toh", "be32toh",
                      "be64toh", "__builtin_bswap16", "__builtin_bswap32", "__builtin_bswap64",
                      "__bswap_16", "__bswap_32", "__bswap_64"});
}

/// A number loaded from bytes through a pointer of another type:
/// `((const struct packed32*)p)->i`, `*(const uint32_t*)p`.
bool loadsThroughCast(const ir::Node& e) {
  const ir::Node* n = stripCasts(&e);
  if (!n || n->kids.empty() ||
      !(n->kind == K::MemberRef || (n->kind == K::Unary && n->opSpelling == "*")))
    return false;
  const ir::Node* cast = strip(n->kids[0]);
  if (!cast || cast->kind != K::Cast || !cast->type || !cast->type->pointee || cast->kids.empty())
    return false;
  const ir::Node* from = stripCasts(cast->kids.back());
  const ir::Type* t = from ? from->type : nullptr;
  return t && t->isPointer && t->pointee &&
         (t->pointee->canonicalKind == ir::Type::Kind::Void || isCharacterElement(t->pointee));
}

struct Decoded {
  long long width = 0;           ///< bytes of the narrowest type it went through
  std::vector<std::string> keys; ///< the places that hold it
  std::string how;
};

/// Whether `e`, as used at `use`, is a number taken from data.
std::optional<Decoded> decoded(const Body& b, const ir::Node* e, const ir::Node& use,
                               const Decoders& d, int depth = 0) {
  e = stripCasts(e);
  if (!e || depth > 3)
    return std::nullopt;
  const long long width = integerWidth(e->type);
  if (!width)
    return std::nullopt;
  if (const long long bytes = composedBytes(b, *e, d))
    return Decoded{std::min(width, bytes), {}, "bytes put together"};
  if (loadsThroughCast(*e))
    return Decoded{width, {}, "a load through a cast"};
  if (e->kind == K::Call) {
    const std::string name = calleeOf(e);
    const ir::Node* f = e->kids.empty() ? nullptr : stripCasts(e->kids[0]);
    if (byteOrderCall(name) || (f && d.decls.count(f->declId) != 0))
      return Decoded{width, {}, "'" + name + "'"};
    if (oneOf(name, {"atoi", "atol", "atoll", "strtol", "strtoul", "strtoll", "strtoull"}))
      return Decoded{width, {}, "'" + name + "'"};
    return std::nullopt;
  }
  if (depth > 0 && width == 1 && loadsByte(*e))
    return Decoded{width, {}, "a byte of it"};
  if (e->kind != K::DeclRef && e->kind != K::MemberRef)
    return std::nullopt;
  const std::string key = keyOf(e);
  const int limit = b.at(use);
  std::optional<Decoded> out;
  // The last store before the use decides; a read into it counts too.
  int best = -1;
  for (const Write& w : b.writes(key)) {
    const int pos = b.at(*w.node);
    if (pos >= limit || pos < best || b.contains(*w.node, use))
      continue;
    if (w.node->kind == K::Unary && w.node->opSpelling == "&") {
      const ir::Node* call = b.parent(*w.node);
      while (call && call->kind != K::Call)
        call = b.parent(*call);
      if (call && oneOf(calleeOf(call), {"memcpy", "fread", "read", "recv"})) {
        best = pos;
        out = Decoded{width, {}, "'" + calleeOf(call) + "'"};
      }
      continue;
    }
    best = pos;
    out = w.value ? decoded(b, w.value, *w.node, d, depth + 1) : std::nullopt;
  }
  if (out) {
    out->width = std::min(out->width, width);
    out->keys.push_back(key);
  }
  return out;
}

Decoders findDecoders(const std::vector<ir::Node*>& functions) {
  Decoders d;
  // Twice: a decoder of 8 bytes calls the one of 4.
  for (int round = 0; round < 2; ++round) {
    for (const ir::Node* fn : functions) {
      if (!fn || fn->declId < 0 || d.decls.count(fn->declId))
        continue;
      std::vector<const ir::Node*> returns;
      flow::walk(*fn, [&](const ir::Node& n) {
        if (n.kind == K::Return && !n.kids.empty() && n.kids[0])
          returns.push_back(&n);
      });
      // Small accessors only: a parser that returns a length does more.
      if (returns.size() != 1)
        continue;
      const Body b(*fn);
      if (b.nodes.size() > 200)
        continue;
      if (decoded(b, returns[0]->kids[0], *returns[0], d))
        d.decls.insert(fn->declId);
    }
  }
  return d;
}

// --- findings ----------------------------------------------------------------

struct Finding {
  const ir::Node* at = nullptr;
  std::vector<int> cwe;
  int integrity = 3;
  std::string symbol;
  std::string message;
};

/// Whether the access `n` stores.
bool stores(const Body& b, const ir::Node& n) {
  const ir::Node* child = &n;
  const ir::Node* p = b.parent(n);
  while (p && (p->kind == K::ParenExpr || p->kind == K::Unexposed)) {
    child = p;
    p = b.parent(*p);
  }
  if (!p || p->kids.empty() || p->kids[0] != child)
    return false;
  return (p->kind == K::Binary && flow::isAssignment(*p)) ||
         (p->kind == K::Unary && oneOf(p->opSpelling, {"++", "--"}));
}

// --- (a) the last character of a string that may be empty --------------------

bool inputCall(const std::string& name) {
  return oneOf(name, {"fgets", "fgets_unlocked", "gets", "fread", "read", "recv", "recvfrom",
                      "getline", "getdelim", "getenv", "secure_getenv"});
}

bool readsOnly(const std::string& name) {
  return oneOf(name,
               {"strlen", "strcmp",  "strncmp", "strcasecmp", "strncasecmp", "strchr", "strrchr",
                "strstr", "printf",  "fprintf", "puts",       "fputs",       "atoi",   "atol",
                "strtol", "strtoul", "fopen",   "stat",       "lstat",       "access", "open"});
}

bool mentionsDecl(const ir::Node& n, int decl) {
  return flow::any(n, [&](const ir::Node& k) { return k.kind == K::DeclRef && k.declId == decl; });
}

/// The string `s`: how it is spelled and the variable it hangs on.
struct Text {
  const ir::Node* node = nullptr;
  std::string key;
  int decl = -1;
};

std::optional<Text> textOfString(const ir::Node* s) {
  s = stripCasts(s);
  if (!s)
    return std::nullopt;
  Text t{s, flow::exprKey(*s), declOf(s)};
  if (s->kind == K::ArraySubscript && s->kids.size() == 2) {
    t.decl = declOf(s->kids[0]);
  }
  return t.decl >= 0 ? std::optional<Text>(t) : std::nullopt;
}

/// `c` says something of what the string holds, not only that it exists.
/// `tested`: `c` is itself what is found true or false.
bool tellsOfContent(const ir::Node& c, const Text& s, const std::set<int>& derived,
                    bool tested = true) {
  const ir::Node* n = strip(&c);
  if (!n)
    return false;
  if (tested && keyOf(n) == s.key)
    return false; // `if (s)`
  if (n->kind == K::Binary && (n->opSpelling == "==" || n->opSpelling == "!=") &&
      n->kids.size() == 2) {
    for (int i = 0; i < 2; ++i) {
      if (keyOf(n->kids[i]) == s.key && literalOf(n->kids[1 - i]) == 0)
        return false;
    }
  }
  if (n->kind == K::Call && inputCall(calleeOf(n)))
    return false;
  if (n->kind == K::DeclRef)
    return n->declId == s.decl || derived.count(n->declId) != 0;
  const bool logical = (n->kind == K::Unary && n->opSpelling == "!") ||
                       (n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||"));
  return std::any_of(n->kids.begin(), n->kids.end(), [&](const ir::Node* k) {
    return k && tellsOfContent(*k, s, derived, logical);
  });
}

struct Origin {
  int integrity = 0;
  std::string how;
};

/// `""`.
bool isEmptyLiteral(const ir::Node* n) {
  n = stripCasts(n);
  return n && n->kind == K::StringLiteral && n->stringValue.size() <= 2;
}

/// Somewhere the function asks whether the string has a first character.
bool testedForEmpty(const Body& b, const Text& s) {
  const auto first = [&](const ir::Node* n) {
    n = stripCasts(n);
    if (!n)
      return false;
    if (n->kind == K::Unary && n->opSpelling == "*" && !n->kids.empty())
      return keyOf(n->kids[0]) == s.key;
    if (n->kind == K::ArraySubscript && n->kids.size() == 2)
      return keyOf(n->kids[0]) == s.key && literalOf(n->kids[1]) == 0;
    return calleeOf(n) == "strlen" && argumentOf(*n, 0) && keyOf(argumentOf(*n, 0)) == s.key;
  };
  return std::any_of(b.conditions.begin(), b.conditions.end(), [&](const Condition& c) {
    return flow::any(*c.expr, [&](const ir::Node& k) {
      if (k.kind == K::Unary && k.opSpelling == "!" && !k.kids.empty())
        return first(k.kids[0]);
      if (k.kind != K::Binary || k.kids.size() != 2 ||
          (k.opSpelling != "==" && k.opSpelling != "!="))
        return false;
      for (int i = 0; i < 2; ++i) {
        if (first(k.kids[i]) && literalOf(k.kids[1 - i]) == 0)
          return true;
      }
      return false;
    });
  });
}

/// Where the string comes from, or nothing when something may have put
/// characters into it.
std::optional<Origin> originOf(const Body& b, const Text& s, const ir::Node& use) {
  const int limit = b.at(use);
  const bool element = s.node->kind == K::ArraySubscript;
  Origin out;
  const bool parameter = b.parameters.count(s.decl) != 0;
  const ir::Type* t = s.node->type;
  // A callee cannot write through a pointer to const.
  const bool constant = t && t->spelling.rfind("const ", 0) == 0;
  if (parameter && !element && t && t->isPointer && t->pointee && isCharacterElement(t->pointee))
    out = {2, "the caller's string"};
  if (element && parameter && b.fn.name == "main")
    out = {3, "an argument of the program"};
  for (const ir::Node* n : b.nodes) {
    if (b.at(*n) >= limit)
      break;
    if (n->kind == K::Var && n->declId == s.decl) {
      // A literal or a list puts characters there.
      const ir::Node* init = n->kids.empty() ? nullptr : stripCasts(n->kids.back());
      if (init && init->kind == K::StringLiteral && n->type && n->type->arraySize &&
          init->stringValue.size() > 2)
        return std::nullopt;
      if (init && n->type && (n->type->isPointer || n->type->arraySize) && isEmptyLiteral(init)) {
        out = {3, "empty here"};
      } else if (init && n->type && n->type->isPointer) {
        const std::string name = calleeOf(init);
        if (name == "getenv" || name == "secure_getenv")
          out = {3, "the value of an environment variable"};
        else
          out = {};
      }
      continue;
    }
    if (n->kind == K::Binary && flow::isAssignment(*n) && n->kids.size() == 2) {
      const ir::Node* target = stripCasts(n->kids[0]);
      if (!target || !mentionsDecl(*target, s.decl))
        continue;
      if (keyOf(target) == s.key) {
        const std::string name = calleeOf(n->kids[1]);
        if (isEmptyLiteral(n->kids[1]))
          out = {3, "empty here"};
        else if (name == "getenv" || name == "secure_getenv")
          out = {3, "the value of an environment variable"};
        else
          out = {};
        continue;
      }
      if (!element || keyOf(target) != keyOf(s.node->kids[0]))
        return std::nullopt; // characters stored
    }
    if (n->kind != K::Call)
      continue;
    const std::string name = calleeOf(n);
    for (size_t i = 0; i + 1 < n->kids.size(); ++i) {
      const ir::Node* a = argumentOf(*n, i);
      if (!a || !mentionsDecl(*a, s.decl))
        continue;
      const ir::Node* plain = stripCasts(a);
      const size_t into = name == "read" || name == "recv" || name == "recvfrom" ? 1 : 0;
      if (inputCall(name) && i == into && plain && keyOf(plain) == s.key)
        out = {3, "read by '" + name + "'"};
      else if ((name == "getline" || name == "getdelim") && i == 0)
        out = {3, "read by '" + name + "'"};
      else if (!readsOnly(name) && !inputCall(name) && !constant)
        return std::nullopt; // it may write the string
    }
  }
  if (!out.integrity && testedForEmpty(b, s))
    out = {2, "a string the function elsewhere finds may be empty"};
  if (!out.integrity)
    return std::nullopt;
  return out;
}

/// The variables computed from what `s` holds.
std::set<int> derivedFrom(const Body& b, const Text& s) {
  std::set<int> out;
  const auto reads = [&](const ir::Node& value) {
    return flow::any(value, [&](const ir::Node& k) {
      if (k.kind == K::Call && !inputCall(calleeOf(&k)) && calleeOf(&k) != "strlen")
        return mentionsDecl(k, s.decl);
      const bool load = k.kind == K::ArraySubscript || (k.kind == K::Unary && k.opSpelling == "*");
      return load && keyOf(&k) != s.key && mentionsDecl(k, s.decl);
    });
  };
  for (const ir::Node* n : b.nodes) {
    if (n->kind == K::Var && !n->kids.empty() && n->kids.back() && reads(*n->kids.back()))
      out.insert(n->declId);
    if (n->kind == K::Binary && flow::isAssignment(*n) && n->kids.size() == 2 && n->kids[1] &&
        declOf(n->kids[0]) >= 0 && reads(*n->kids[1]))
      out.insert(declOf(n->kids[0]));
  }
  return out;
}

/// Whether the statements around `n` all hold `use` too: no branch between.
bool unconditionalFor(const Body& b, const ir::Node& n, const ir::Node& use) {
  for (const ir::Node* p = b.parent(n); p; p = b.parent(*p)) {
    if (b.contains(*p, use))
      return true;
    if (p->kind == K::If || p->kind == K::Switch || isLoop(*p) || p->kind == K::Conditional)
      return false;
  }
  return true;
}

/// The statement whose condition `c` is part of.
const ir::Node* statementOf(const Body& b, const Condition& c) {
  const ir::Node* s = c.owner;
  while (s && (s->kind == K::ParenExpr || s->kind == K::Unexposed ||
               (s->kind == K::Binary && (s->opSpelling == "&&" || s->opSpelling == "||"))))
    s = b.parent(*s);
  return s ? s : c.owner;
}

/// An `if` in another branch or long closed, which lets both ways through,
/// says nothing of what holds at `use`.
bool beside(const Body& b, const Condition& c, const ir::Node& use) {
  const ir::Node* s = statementOf(b, c);
  return s->kind == K::If && !b.contains(*s, use) && !leaves(*s);
}

/// `e` being `truth` excludes that `key` is 0.
bool excludesZero(const ir::Node& e, const std::string& key, bool truth) {
  const ir::Node* n = stripCasts(&e);
  if (!n)
    return false;
  const auto isKey = [&](const ir::Node* side) {
    side = stripCasts(side);
    if (side && side->kind == K::Binary && (side->opSpelling == "+" || side->opSpelling == "-") &&
        side->kids.size() == 2 && literalOf(side->kids[1]))
      side = stripCasts(side->kids[0]);
    return side && keyOf(side) == key;
  };
  if (keyOf(n) == key)
    return truth;
  if (n->kind == K::Unary && n->opSpelling == "!" && !n->kids.empty())
    return excludesZero(*n->kids[0], key, !truth);
  if (n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||") &&
      n->kids.size() == 2) {
    const bool l = excludesZero(*n->kids[0], key, truth);
    const bool r = excludesZero(*n->kids[1], key, truth);
    // A true `&&` and a false `||` say something of both operands.
    return (n->opSpelling == "&&") == truth ? l || r : l && r;
  }
  if (n->kind == K::Binary && flow::isComparison(n->opSpelling) && n->kids.size() == 2) {
    for (int i = 0; i < 2; ++i) {
      if (!isKey(n->kids[i]))
        continue;
      std::string op = i ? mirrored(n->opSpelling) : n->opSpelling;
      if (!truth)
        op = negated(op);
      const auto v = literalOf(n->kids[1 - i]);
      return op == ">" || (op == ">=" && v && *v > 0) || (op == "!=" && v == 0) ||
             (op == "==" && (!v || *v != 0));
    }
    return false;
  }
  // `if (!usable(n))`: the callee may well refuse 0.
  if (n->kind == K::Call) {
    return flow::any(*n, [&](const ir::Node& k) {
      return (k.kind == K::DeclRef || k.kind == K::MemberRef) && flow::exprKey(k) == key;
    });
  }
  return false;
}

/// Whether the condition keeps a zero `key` away from `use`.
bool testsZero(const Body& b, const Condition& c, const std::string& key, const ir::Node& use) {
  const auto mentions = [&] {
    return flow::any(*c.expr, [&](const ir::Node& k) { return keyOf(&k) == key; });
  };
  const ir::Node* s = c.owner;
  if (s->kind == K::Binary) // `n && p[n - 1]`, `!n || p[n - 1]`
    return b.contains(*s, use) && excludesZero(*c.expr, key, s->opSpelling == "&&");
  if (s->kind == K::Switch)
    return mentions();
  const bool inside = b.contains(*s, use);
  if (s->kind == K::If && s->kids.size() >= 2) {
    const size_t cond =
        static_cast<size_t>(std::find(s->kids.begin(), s->kids.end(), c.expr) - s->kids.begin());
    const ir::Node* then = cond + 1 < s->kids.size() ? s->kids[cond + 1] : nullptr;
    const ir::Node* other = cond + 2 < s->kids.size() ? s->kids[cond + 2] : nullptr;
    if (then && b.contains(*then, use))
      return excludesZero(*c.expr, key, true);
    if (other && b.contains(*other, use))
      return excludesZero(*c.expr, key, false);
    if (then && leaves(*then))
      return excludesZero(*c.expr, key, false);
    return other && leaves(*other) && excludesZero(*c.expr, key, true);
  }
  if (s->kind == K::Conditional && s->kids.size() == 3) {
    if (!inside)
      return mentions(); // an assertion
    return excludesZero(*c.expr, key, b.contains(*s->kids[1], use));
  }
  // A loop: its condition holds inside and is false after it.
  return excludesZero(*c.expr, key, inside);
}

/// `ok = n > 0;`: the result of a test of one of `keys` is kept, and what is
/// later asked of it is not followed.
bool testKept(const Body& b, const std::vector<std::string>& keys, const ir::Node& use) {
  const auto compares = [&](const ir::Node& value) {
    return flow::any(value, [&](const ir::Node& k) {
      return k.kind == K::Binary && flow::isComparison(k.opSpelling) &&
             flow::any(k, [&](const ir::Node& x) {
               return std::find(keys.begin(), keys.end(), keyOf(&x)) != keys.end();
             });
    });
  };
  return std::any_of(b.nodes.begin(), b.nodes.end(), [&](const ir::Node* n) {
    if (b.at(*n) >= b.at(use))
      return false;
    if (n->kind == K::Var)
      return !n->kids.empty() && n->kids.back() && compares(*n->kids.back());
    return n->kind == K::Binary && flow::isAssignment(*n) && n->kids.size() == 2 && n->kids[1] &&
           compares(*n->kids[1]);
  });
}

void lastCharacter(const Body& b, const ir::Node& n, const Decoders& d, std::vector<Finding>& out) {
  if (n.kind != K::ArraySubscript || n.kids.size() != 2)
    return;
  const ir::Node* index = stripCasts(n.kids[1]);
  if (!index || index->kind != K::Binary || index->opSpelling != "-" || index->kids.size() != 2 ||
      literalOf(index->kids[1]) != 1)
    return;
  const ir::Node* length = stripCasts(index->kids[0]);
  if (!length)
    return;
  const ir::Node* base = stripCasts(n.kids[0]);
  if (!base)
    return;
  const int here = b.at(n);
  const ir::Node* string = calleeOf(length) == "strlen" ? argumentOf(*length, 0) : nullptr;
  int through = -1;
  if (!string && length->kind == K::DeclRef) {
    // `n = strlen(s)`: the last store before the use.
    const Write* last = nullptr;
    const std::vector<Write> writes = b.writes(flow::exprKey(*length));
    const ir::Node* loop = b.loopAround(n);
    bool carried = false; // it changes in the loop around the use
    for (const Write& w : writes) {
      if (b.at(*w.node) < here)
        last = &w;
      else if (loop && b.contains(*loop, *w.node))
        carried = true;
    }
    if (!carried && last && last->value && calleeOf(last->value) == "strlen" &&
        unconditionalFor(b, *last->node, n)) {
      string = argumentOf(*stripCasts(last->value), 0);
      through = length->declId;
    }
  }

  const std::string spelled = textOf(base);
  const int cwe = stores(b, n) ? 787 : 125;
  if (string) {
    const auto s = textOfString(string);
    if (!s || keyOf(base) != s->key)
      return;
    const auto origin = originOf(b, *s, n);
    if (!origin)
      return;
    const std::set<int> derived = derivedFrom(b, *s);
    if (through >= 0 && testKept(b, {keyOf(length)}, n))
      return;
    for (const Condition& c : b.conditions) {
      if (b.at(*c.expr) >= here || b.contains(*c.expr, n))
        continue;
      if (beside(b, c, n))
        continue;
      if (through >= 0 && mentionsDecl(*c.expr, through))
        return;
      if (tellsOfContent(*c.expr, *s, derived))
        return;
    }
    out.push_back({&n,
                   {cwe, 124},
                   origin->integrity,
                   spelled,
                   "'" + spelled +
                       "[strlen - 1]' is before the start when the string is empty; it "
                       "is " +
                       origin->how + " and nothing here says it is not"});
    return;
  }

  // `p[len - 1]` with a length taken from data.
  if (length->kind != K::DeclRef && length->kind != K::MemberRef)
    return;
  const auto from = decoded(b, length, n, d);
  if (!from)
    return;
  std::vector<std::string> keys = from->keys;
  keys.push_back(flow::exprKey(*length));
  for (const Condition& c : b.conditions) {
    if (b.at(*c.expr) >= here || b.contains(*c.expr, n))
      continue;
    if (std::any_of(keys.begin(), keys.end(),
                    [&](const std::string& key) { return testsZero(b, c, key, n); }))
      return;
  }
  if (testKept(b, keys, n))
    return;
  // A step or a sum on the way may have moved it off zero.
  for (const std::string& key : keys) {
    for (const Write& w : b.writes(key)) {
      if (b.at(*w.node) < here && !w.value && w.node->kind != K::Var &&
          !(w.node->kind == K::Unary && w.node->opSpelling == "&"))
        return;
    }
  }
  const std::string of = textOf(length);
  out.push_back({&n,
                 {cwe, 124},
                 3,
                 of,
                 "'" + spelled + "[" + of + " - 1]' is before the start when '" + of +
                     "' is 0; it is taken from data (" + from->how + ") and never tested"});
}

// --- (b) used first, tested afterwards ---------------------------------------

/// An element read or written at `variable + offset`.
struct Access {
  const ir::Node* node = nullptr;
  const ir::Node* variable = nullptr;
  long long offset = 0;
  std::optional<long long> length; ///< of the array, when it is declared with one
  const ir::Type* element = nullptr;
};

/// The integer terms of a sum: one variable and a constant.
bool terms(const ir::Node* n, int sign, const ir::Node*& variable, long long& offset,
           const ir::Node** pointer) {
  n = stripCasts(n);
  if (!n)
    return false;
  if (n->kind == K::Binary && (n->opSpelling == "+" || n->opSpelling == "-") && n->kids.size() == 2)
    return terms(n->kids[0], sign, variable, offset, pointer) &&
           terms(n->kids[1], n->opSpelling == "-" ? -sign : sign, variable, offset, pointer);
  if (const auto v = literalOf(n)) {
    offset += sign * *v;
    return true;
  }
  if (n->type && (n->type->isPointer || n->type->arraySize)) {
    if (!pointer || *pointer || sign < 0)
      return false;
    *pointer = n;
    return true;
  }
  if (n->kind != K::DeclRef || variable || sign < 0)
    return false;
  variable = n;
  return true;
}

std::optional<Access> accessOf(const ir::Node& n) {
  Access a;
  a.node = &n;
  a.element = n.type;
  if (n.kind == K::ArraySubscript && n.kids.size() == 2) {
    const ir::Node* base = stripCasts(n.kids[0]);
    if (!base || !base->type || !terms(n.kids[1], 1, a.variable, a.offset, nullptr))
      return std::nullopt;
    if (base->type->arraySize)
      a.length = static_cast<long long>(*base->type->arraySize);
  } else if (n.kind == K::Unary && n.opSpelling == "*" && n.kids.size() == 1) {
    const ir::Node* pointer = nullptr;
    if (!terms(n.kids[0], 1, a.variable, a.offset, &pointer) || !pointer)
      return std::nullopt;
    if (pointer->type->arraySize)
      a.length = static_cast<long long>(*pointer->type->arraySize);
  } else {
    return std::nullopt;
  }
  return a.variable ? std::optional<Access>(a) : std::nullopt;
}

/// `variable op bound`, the variable on the left; truthiness is `!= 0`.
struct Test {
  std::string op;
  std::optional<long long> value;
};

std::optional<Test> testOf(const ir::Node& c, int decl, bool negate) {
  const ir::Node* n = stripCasts(&c);
  if (!n)
    return std::nullopt;
  std::optional<Test> out;
  if (n->kind == K::DeclRef && n->declId == decl) {
    out = Test{"!=", 0};
  } else if (n->kind == K::Unary && n->opSpelling == "!" && !n->kids.empty() &&
             declOf(n->kids[0]) == decl) {
    out = Test{"==", 0};
  } else if (n->kind == K::Binary && flow::isComparison(n->opSpelling) && n->kids.size() == 2) {
    for (int i = 0; i < 2; ++i) {
      if (declOf(n->kids[i]) != decl)
        continue;
      out = Test{i ? mirrored(n->opSpelling) : n->opSpelling, literalOf(n->kids[1 - i])};
      break;
    }
  }
  if (out && negate)
    out->op = negated(out->op);
  return out;
}

/// The access needs `test` to hold; the test stands for the lower bound.
bool lowerBound(const Test& t, long long offset) {
  if (!t.value)
    return false;
  const long long least = -offset; // the smallest variable that stays inside
  return (t.op == ">=" && *t.value == least) || (t.op == ">" && *t.value == least - 1) ||
         (t.op == "!=" && *t.value == least - 1 && least >= 0);
}

/// The test stands for the upper bound of what was accessed.
bool upperBound(const Test& t, const Access& a) {
  if (a.offset != 0 || !(t.op == "<" || t.op == "<=" || t.op == "!="))
    return false;
  if (a.length)
    return t.value && *t.value == *a.length - (t.op == "<=" ? 1 : 0);
  // Without a declared length, only elements that cannot be a terminator: a
  // string may be read up to its NUL whatever the count says.
  return t.op == "<" && !t.value && a.element && !a.element->isPointer && !a.element->arraySize &&
         integerWidth(a.element) > 1;
}

/// `n` is the variable, or it and a constant.
bool isValueOf(const ir::Node* n, int decl) {
  const ir::Node* variable = nullptr;
  long long offset = 0;
  return terms(n, 1, variable, offset, nullptr) && variable && variable->declId == decl;
}

/// `c` compares the variable itself with something (`v < n`, `v - 1 >= 0`,
/// `!v`, `v && ...`), not merely an element it indexes.
bool comparesDecl(const ir::Node& c, int decl, bool tested = true) {
  const ir::Node* n = stripCasts(&c);
  if (!n)
    return false;
  if (tested && declOf(n) == decl)
    return true;
  if (n->kind == K::Binary && flow::isComparison(n->opSpelling) && n->kids.size() == 2 &&
      (isValueOf(n->kids[0], decl) || isValueOf(n->kids[1], decl)))
    return true;
  const bool logical = (n->kind == K::Unary && n->opSpelling == "!") ||
                       (n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||"));
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return k && comparesDecl(*k, decl, logical); });
}

/// Something before `here` compares the variable, and it did not change since.
bool testedBefore(const Body& b, const ir::Node& here, int decl) {
  const ir::Node* loop = b.loopAround(here);
  bool changes = false;
  if (loop) {
    const std::vector<Write> writes = b.writes(b.declKey(decl));
    changes = std::any_of(writes.begin(), writes.end(),
                          [&](const Write& w) { return b.contains(*loop, *w.node); });
  }
  for (const Condition& c : b.conditions) {
    if (b.at(*c.expr) >= b.at(here) || b.contains(*c.expr, here))
      continue;
    if (changes && !b.contains(*loop, *c.expr))
      continue;
    if (comparesDecl(*c.expr, decl))
      return true;
  }
  return false;
}

void chainOperands(const ir::Node& n, const std::string& op, std::vector<const ir::Node*>& out) {
  const ir::Node* s = strip(&n);
  if (s && s->kind == K::Binary && s->opSpelling == op && s->kids.size() == 2) {
    chainOperands(*s->kids[0], op, out);
    chainOperands(*s->kids[1], op, out);
  } else {
    out.push_back(&n);
  }
}

/// The accesses `n` certainly makes (not those behind `&&`, `||` or `?:`,
/// except inside an operand that is evaluated first).
void certainAccesses(const ir::Node& n, std::vector<Access>& out) {
  if (n.kind == K::SizeOf || (n.kind == K::Unary && n.opSpelling == "&"))
    return;
  if (const auto a = accessOf(n))
    out.push_back(*a);
  size_t count = n.kids.size();
  if ((n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||")) ||
      n.kind == K::Conditional)
    count = std::min<size_t>(count, 1);
  for (size_t i = 0; i < count; ++i) {
    if (n.kids[i])
      certainAccesses(*n.kids[i], out);
  }
}

Finding late(const Body& b, const Access& a, bool before) {
  const std::string index = textOf(a.variable);
  const int general = stores(b, *a.node) ? 787 : 125;
  return {a.node,
          {general, before ? 127 : 126},
          3,
          index,
          "'" + textOf(a.node) + "' is accessed before '" + index + "' is tested for the " +
              (before ? "start" : "end") + ": the test comes too late"};
}

void testedTooLate(const Body& b, const ir::Node& n, IndexRule rule, std::vector<Finding>& out) {
  const bool before = rule == IndexRule::Before;
  if (n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||")) {
    const ir::Node* p = b.parent(n);
    while (p && (p->kind == K::ParenExpr || p->kind == K::Unexposed))
      p = b.parent(*p);
    if (p && p->kind == K::Binary && p->opSpelling == n.opSpelling)
      return; // part of a longer chain
    std::vector<const ir::Node*> operands;
    chainOperands(n, n.opSpelling, operands);
    for (size_t i = 0; i + 1 < operands.size(); ++i) {
      std::vector<Access> accesses;
      certainAccesses(*operands[i], accesses);
      for (const Access& a : accesses) {
        const int decl = a.variable->declId;
        bool guarded = testedBefore(b, n, decl);
        for (size_t j = 0; j <= i && !guarded; ++j)
          guarded = comparesDecl(*operands[j], decl);
        if (guarded)
          continue;
        for (size_t j = i + 1; j < operands.size(); ++j) {
          const auto t = testOf(*operands[j], decl, n.opSpelling == "||");
          if (t && (before ? lowerBound(*t, a.offset) : upperBound(*t, a))) {
            out.push_back(late(b, a, before));
            return;
          }
        }
      }
    }
    return;
  }
  // `x = a[i]; if (i >= n) return;`
  if (n.kind != K::Compound)
    return;
  for (size_t i = 0; i + 1 < n.kids.size(); ++i) {
    const ir::Node* first = n.kids[i];
    const ir::Node* next = n.kids[i + 1];
    if (!first || !next || next->kind != K::If || next->kids.size() != 2 || !next->kids[0] ||
        !next->kids[1] || !leaves(*next->kids[1]))
      continue;
    const ir::Node* s = strip(first);
    if (!s || !(s->kind == K::DeclStmt || s->kind == K::Var ||
                (s->kind == K::Binary && flow::isAssignment(*s))))
      continue;
    std::vector<Access> accesses;
    certainAccesses(*first, accesses);
    for (const Access& a : accesses) {
      const int decl = a.variable->declId;
      const std::vector<Write> writes = b.writes(b.declKey(decl));
      if (std::any_of(writes.begin(), writes.end(),
                      [&](const Write& w) { return b.contains(*first, *w.node); }) ||
          testedBefore(b, *a.node, decl))
        continue;
      std::vector<const ir::Node*> operands;
      chainOperands(*next->kids[0], "||", operands);
      for (const ir::Node* o : operands) {
        // The test that leaves, turned round: what must hold to go on.
        const auto t = testOf(*o, decl, true);
        if (t && (before ? lowerBound(*t, a.offset) : upperBound(*t, a))) {
          out.push_back(late(b, a, before));
          return;
        }
      }
    }
  }
}

// --- (d) a bounds check whose sum wraps ---------------------------------------

/// Something before the check limits `key` from above.
bool limited(const Body& b, const ir::Node& check, const std::string& key) {
  for (const Condition& c : b.conditions) {
    if (b.at(*c.expr) >= b.at(check) || c.expr == &check)
      continue;
    // Inside the branch an `x < limit` holds; elsewhere the test that leaves.
    const bool inside =
        c.owner->kind != K::Binary && b.contains(*c.owner, check) && !b.contains(*c.expr, check);
    const bool found = flow::any(*c.expr, [&](const ir::Node& k) {
      if (k.kind != K::Binary || !isOrderTest(k.opSpelling) || k.kids.size() != 2)
        return false;
      for (int i = 0; i < 2; ++i) {
        if (keyOf(k.kids[i]) != key)
          continue;
        const std::string op = i ? mirrored(k.opSpelling) : k.opSpelling;
        if (inside ? op[0] == '<' : op[0] == '>')
          return true;
      }
      return false;
    });
    if (found)
      return true;
  }
  return false;
}

void wrappingCheck(const Body& b, const ir::Node& n, const Decoders& d, std::vector<Finding>& out) {
  if (n.kind != K::Binary || !isOrderTest(n.opSpelling) || n.kids.size() != 2)
    return;
  // Only in the condition of an `if`.
  const ir::Node* p = b.parent(n);
  const ir::Node* child = &n;
  while (p && (p->kind == K::ParenExpr || p->kind == K::Unexposed ||
               (p->kind == K::Binary && (p->opSpelling == "&&" || p->opSpelling == "||")))) {
    child = p;
    p = b.parent(*p);
  }
  if (!p || p->kind != K::If ||
      std::none_of(b.conditions.begin(), b.conditions.end(),
                   [&](const Condition& c) { return c.owner == p && c.expr == child; }))
    return;
  for (int side = 0; side < 2; ++side) {
    const ir::Node* sum = stripCasts(n.kids[side]);
    const ir::Node* bound = stripCasts(n.kids[1 - side]);
    if (!sum || !bound || sum->kind != K::Binary || sum->opSpelling != "+" ||
        sum->kids.size() != 2 || !sum->type || literalOf(bound))
      continue;
    const auto type = midend::intTypeOf(sum->type);
    if (!type || type->isSigned || (type->width != 32 && type->width != 64))
      continue;
    const long long width = type->width / 8;
    for (int i = 0; i < 2; ++i) {
      const ir::Node* x = stripCasts(sum->kids[i]);
      const ir::Node* y = stripCasts(sum->kids[1 - i]);
      if (!x || !y || integerWidth(x->type) != width || literalOf(x))
        continue;
      const auto from = decoded(b, x, n, d);
      if (!from || from->width != width || limited(b, n, keyOf(x)))
        continue;
      const auto named = [](const ir::Node* n) {
        const std::string text = textOf(n);
        return text.empty() && n->kind == K::Call ? calleeOf(n) + "(...)" : text;
      };
      const std::string left = named(x), right = named(y);
      out.push_back({sum,
                     {190},
                     3,
                     left,
                     "the bounds check adds '" + left + "' and '" + right + "', which can wrap: '" +
                         left + "' is taken from data (" + from->how + ") and nothing limits it"});
      return;
    }
  }
}

} // namespace

std::vector<analysis::AnalysisResult> indexMistakes(const ir::TranslationUnit& tu, IndexRule rule,
                                                    const analysis::Defect& base) {
  std::vector<analysis::AnalysisResult> out;
  for (const ir::Diagnostic& diagnostic : tu.diagnostics) {
    if (diagnostic.severity == ir::Diagnostic::Severity::Fatal)
      return out;
  }
  const std::vector<ir::Node*> functions = ir::collectFunctions(tu);
  const Decoders decoders = rule == IndexRule::After ? Decoders{} : findDecoders(functions);
  for (const ir::Node* fn : functions) {
    if (!fn || fn->isSystemHeader || tu.systemHeaders.count(fn->loc.file))
      continue;
    // After a compile error a check may be among the statements lost.
    const bool broken =
        std::any_of(tu.diagnostics.begin(), tu.diagnostics.end(), [&](const ir::Diagnostic& d) {
          return d.severity == ir::Diagnostic::Severity::Error && d.loc.file == fn->loc.file &&
                 fn->loc.offset <= d.loc.offset && d.loc.offset <= fn->endOffset;
        });
    if (broken)
      continue;
    const Body body(*fn);
    std::vector<Finding> findings;
    for (const ir::Node* n : body.nodes) {
      if (rule == IndexRule::Wraps) {
        wrappingCheck(body, *n, decoders, findings);
        continue;
      }
      testedTooLate(body, *n, rule, findings);
      if (rule == IndexRule::Before)
        lastCharacter(body, *n, decoders, findings);
    }
    if (findings.empty())
      continue;
    analysis::AnalysisResult result;
    result.function = fn->name;
    result.file = fn->loc.file;
    std::set<std::pair<unsigned, std::string>> seen; // one per line and index
    for (const Finding& f : findings) {
      if (!seen.insert({f.at->loc.line, f.symbol}).second)
        continue;
      analysis::Defect defect = base;
      defect.taxonomy.cwe = f.cwe;
      defect.integrity = f.integrity;
      defect.location = {f.at->loc.file, static_cast<int>(f.at->loc.line),
                         static_cast<int>(f.at->loc.col)};
      defect.function = fn->name;
      defect.notes.push_back(f.message);
      analysis::DefectEvent event;
      event.kind = "flow";
      event.symbol = f.symbol;
      event.loc = defect.location;
      defect.events.push_back(std::move(event));
      result.defects.push_back(std::move(defect));
    }
    out.push_back(std::move(result));
  }
  return out;
}

} // namespace kagami::checkers
