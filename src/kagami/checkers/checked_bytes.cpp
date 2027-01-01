// src/kagami/checkers/checked_bytes.cpp — T-96. A forward analysis of each
// function: what the checks on a path say its pointers hold, against what the
// accesses take. Pointers are followed by constant steps only; a pointer set
// from anything else, or checked against an unknown extent, is left alone.

#include "checkers/checked_bytes.h"

#include "midend/cfg.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace kagami::checkers {

namespace {

using K = ir::Node::Kind;

constexpr size_t kMaxBlocks = 3000;
constexpr long long kMaxStep = 1 << 20;

/// A variable, or a member of one (`msg.v4`, `s->pointer`).
using Key = std::pair<int, int>; // declId, member declId or -1

struct Ptr {
  int region = 0;
  long long off = 0;
  bool operator==(const Ptr&) const = default;
};

struct Region {
  long long checked = 0; ///< bytes from its start the checks on every path cover
  long long assumed = 0; ///< bytes that some check may speak of: no report within
  bool unknown = false;  ///< checked against an extent not known here
  unsigned line = 0;     ///< of the check that covers `checked`
  bool operator==(const Region&) const = default;
};

/// An integer that says how many bytes are left: `value + delta` from the start
/// of the region.
struct Length {
  int region = 0;
  long long delta = 0;
  bool operator==(const Length&) const = default;
};

struct State {
  std::map<Key, Ptr> pointers;
  std::map<int, Region> regions;
  std::map<Key, Length> lengths;
  bool operator==(const State&) const = default;
};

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

bool isPointer(const ir::Node* n) { return n && n->type && n->type->isPointer; }

bool isPrefix(const ir::Node& unary) {
  // The leftmost token of the operand: `s->n` is located at `n`.
  const ir::Node* first = unary.kids.empty() ? nullptr : unary.kids.front();
  while (first && !first->kids.empty() && first->kids.front() &&
         first->kids.front()->loc.offset < first->loc.offset)
    first = first->kids.front();
  return first && unary.loc.offset < first->loc.offset;
}

/// Bytes of what a pointer points to; `void*` steps by one.
long long stepOf(const ir::Node* pointer) {
  if (!isPointer(pointer) || !pointer->type->pointee)
    return 0;
  const long long size = pointer->type->pointee->sizeBytes;
  if (size)
    return size;
  return pointer->type->pointee->canonicalKind == ir::Type::Kind::Void ? 1 : 0;
}

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

bool namesLength(const std::string& name) {
  const std::string n = lower(name);
  for (const char* part : {"len", "size", "left", "remain", "avail", "count", "cap"}) {
    if (n.find(part) != std::string::npos)
      return true;
  }
  return false;
}

/// A count of bytes; `value_count` or `capacity` may well count elements.
bool namesByteCount(const std::string& name) {
  const std::string n = lower(name);
  return namesLength(n) && n.find("count") == std::string::npos &&
         (n.find("capacity") == std::string::npos);
}

/// `ep`, `end`, `snapend`, `limit`: where a buffer stops.
bool namesEnd(const std::string& name) {
  const std::string n = lower(name);
  if (n == "ep" || n == "ep2" || n == "stop" || n == "eob")
    return true;
  for (const char* part : {"end", "limit", "last"}) {
    if (n.find(part) != std::string::npos)
      return true;
  }
  return false;
}

/// `check_room(p, 4)`, `ensure(p, n)`: it may know more than the caller does.
bool namesCheck(const std::string& name) {
  const std::string n = lower(name);
  for (const char* part : {"check", "need", "ensure", "require", "valid", "verify"}) {
    if (n.find(part) != std::string::npos)
      return true;
  }
  return false;
}

/// Without parentheses and implicit wrappers, which carry no type; casts stay.
const ir::Node* typed(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
    n = n->kids.front();
  return n;
}

/// The bytes from `parameter` to where `address` points, when that is constant.
std::optional<long long> offsetFrom(const ir::Node* address, int parameter) {
  address = typed(address);
  if (!address)
    return std::nullopt;
  if (address->kind == K::DeclRef)
    return address->declId == parameter ? std::optional<long long>(0) : std::nullopt;
  if (address->kind == K::Cast && !address->kids.empty())
    return offsetFrom(address->kids.back(), parameter);
  if (address->kind == K::Binary && address->opSpelling == "+" && address->kids.size() == 2 &&
      isPointer(typed(address->kids[0]))) {
    const auto base = offsetFrom(address->kids[0], parameter);
    const ir::Node* count = bare(address->kids[1]);
    if (base && count && count->intValue && *count->intValue >= 0 && *count->intValue < kMaxStep)
      return *base + *count->intValue * stepOf(typed(address->kids[0]));
  }
  return std::nullopt;
}

/// The bytes a small function always reads through its only pointer parameter:
/// its body is one `return` without a condition (a load of a big-endian number
/// and the like). 0: not such a function, or none that are certain.
long long bytesAlwaysRead(const ir::Node& fn) {
  int parameter = -1;
  const ir::Node* body = nullptr;
  for (const ir::Node* k : fn.kids) {
    if (k && k->kind == K::ParmVar && isPointer(k)) {
      if (parameter >= 0)
        return 0;
      parameter = k->declId;
    } else if (k && k->kind == K::Compound) {
      body = k;
    }
  }
  if (parameter < 0 || !body || body->kids.size() != 1 || body->kids[0]->kind != K::Return)
    return 0;
  long long bytes = 0;
  bool conditional = false;
  const std::function<void(const ir::Node&)> visit = [&](const ir::Node& n) {
    conditional = conditional || n.kind == K::Conditional ||
                  (n.kind == K::Unary && n.opSpelling == "&") ||
                  (n.kind == K::Binary && (n.opSpelling == "&&" || n.opSpelling == "||"));
    const bool member = n.kind == K::MemberRef && !n.kids.empty() && isPointer(typed(n.kids[0]));
    const bool element = n.kind == K::ArraySubscript && n.kids.size() == 2;
    if (member || element || (n.kind == K::Unary && n.opSpelling == "*" && !n.kids.empty())) {
      auto at = offsetFrom(n.kids[0], parameter);
      long long size = stepOf(typed(n.kids[0]));
      if (element) {
        const ir::Node* index = bare(n.kids[1]);
        if (at && index && index->intValue && *index->intValue >= 0 && *index->intValue < kMaxStep)
          *at += *index->intValue * size;
        else
          at.reset();
      }
      // Where a member lies is not known here, unless it is all there is.
      if (member && (!n.type || n.type->sizeBytes != size))
        at.reset();
      if (at)
        bytes = std::max(bytes, *at + size);
    }
    for (const ir::Node* k : n.kids) {
      if (k)
        visit(*k);
    }
  };
  visit(*body);
  return conditional ? 0 : bytes;
}

/// An expression as a sum: tracked pointers, ends of buffers, lengths, a
/// constant, and anything else.
struct Sum {
  std::vector<std::pair<Ptr, int>> pointers; ///< with its sign
  int ends = 0;                              ///< untracked pointers, signed
  std::vector<std::pair<Length, int>> lengths;
  std::vector<std::pair<std::string, int>> names; ///< of the tracked pointers
  int unpaired = 0;                               ///< lengths of no known buffer
  long long constant = 0;
  bool other = false;
};

class Analysis {
 public:
  Analysis(const ir::Node& function, const ReadSizes& helpers)
      : function_(function), helpers_(helpers) {}

  std::vector<ShortCheck> run();

 private:
  // --- variables ---------------------------------------------------------
  std::optional<Key> keyOf(const ir::Node* n) const {
    n = bare(n);
    if (!n)
      return std::nullopt;
    if (n->kind == K::DeclRef && n->declId >= 0)
      return Key{n->declId, -1};
    if (n->kind == K::MemberRef && n->declId >= 0 && !n->kids.empty()) {
      const ir::Node* base = bare(n->kids.front());
      if (base && base->kind == K::DeclRef && base->declId >= 0 && locals_.count(base->declId))
        return Key{base->declId, n->declId};
    }
    return std::nullopt;
  }

  int fresh(const ir::Node& at, Key key) {
    const auto id = std::make_tuple(at.id, key.first, key.second);
    const auto [it, added] = regionIds_.emplace(id, next_);
    if (added)
      ++next_;
    return it->second;
  }

  std::optional<long long> constant(const ir::Node* n, int depth = 0) const {
    n = bare(n);
    if (!n || depth > 8)
      return std::nullopt;
    if (n->kind == K::IntegerLiteral || n->kind == K::CharacterLiteral)
      return n->intValue;
    if (n->kind == K::SizeOf)
      return n->sizeValue;
    if (n->kind == K::DeclRef && n->intValue)
      return n->intValue;
    if (n->kind == K::Binary && n->kids.size() == 2) {
      const auto a = constant(n->kids[0], depth + 1), b = constant(n->kids[1], depth + 1);
      if (!a || !b || std::llabs(*a) > kMaxStep || std::llabs(*b) > kMaxStep)
        return std::nullopt;
      if (n->opSpelling == "+")
        return *a + *b;
      if (n->opSpelling == "-")
        return *a - *b;
      if (n->opSpelling == "*")
        return *a * *b;
    }
    if (n->kind == K::Unary && n->opSpelling == "-" && !n->kids.empty()) {
      if (const auto v = constant(n->kids[0], depth + 1))
        return -*v;
    }
    return std::nullopt;
  }

  // --- addresses ---------------------------------------------------------
  /// The pointer a pointer expression makes, when it is a tracked one moved
  /// by a constant.
  std::optional<Ptr> pointerOf(const State& st, const ir::Node* n, int depth = 0) const {
    n = bare(n);
    if (!n || depth > 16)
      return std::nullopt;
    if (const auto key = keyOf(n)) {
      const auto it = st.pointers.find(*key);
      if (it != st.pointers.end())
        return it->second;
    }
    if (n->kind == K::Unary && !n->kids.empty()) {
      if (n->opSpelling == "&")
        return addressOf(st, n->kids[0], depth + 1);
      // `*p++` takes the value before the step and `*++p` the one after it.
      // A condition is looked at once the step is made.
      if (n->opSpelling == "++" || n->opSpelling == "--") {
        auto p = pointerOf(st, n->kids[0], depth + 1);
        const long long by = (n->opSpelling == "++" ? 1 : -1) * stepOf(n);
        if (p && isPrefix(*n) && !afterwards_)
          p->off += by;
        else if (p && !isPrefix(*n) && afterwards_)
          p->off -= by;
        return p;
      }
    }
    if (n->kind == K::Binary && n->kids.size() == 2 &&
        (n->opSpelling == "+" || n->opSpelling == "-")) {
      for (int side = 0; side < (n->opSpelling == "+" ? 2 : 1); ++side) {
        const auto base = pointerOf(st, n->kids[side], depth + 1);
        const auto k = constant(n->kids[1 - side]);
        const long long step = stepOf(bare(n->kids[side]));
        if (base && k && step && std::llabs(*k) <= kMaxStep)
          return Ptr{base->region, base->off + (n->opSpelling == "+" ? *k : -*k) * step};
      }
    }
    // An array member decays to its address.
    if (n->kind == K::MemberRef && n->type && !n->type->isPointer && n->type->elementType)
      return addressOf(st, n, depth + 1);
    return std::nullopt;
  }

  /// Where an lvalue is, when it is behind a tracked pointer.
  std::optional<Ptr> addressOf(const State& st, const ir::Node* n, int depth = 0) const {
    n = bare(n);
    if (!n || depth > 16)
      return std::nullopt;
    if (n->kind == K::Unary && n->opSpelling == "*" && !n->kids.empty())
      return pointerOf(st, n->kids[0], depth + 1);
    if (n->kind == K::ArraySubscript && n->kids.size() == 2) {
      const auto k = constant(n->kids[1]);
      if (!k || std::llabs(*k) > kMaxStep || !n->type || !n->type->sizeBytes)
        return std::nullopt;
      auto base = pointerOf(st, n->kids[0], depth + 1);
      if (!base)
        return std::nullopt;
      base->off += *k * static_cast<long long>(n->type->sizeBytes);
      return base;
    }
    if (n->kind == K::MemberRef && !n->kids.empty() && n->fieldOffset >= 0) {
      const ir::Node* of = bare(n->kids.front());
      auto base = isPointer(of) ? pointerOf(st, of, depth + 1) : addressOf(st, of, depth + 1);
      if (!base)
        return std::nullopt;
      base->off += n->fieldOffset;
      return base;
    }
    return std::nullopt;
  }

  static std::string nameOf(const ir::Node* n) {
    n = bare(n);
    while (n && n->name.empty() && !n->kids.empty())
      n = bare(n->kids.front());
    return n ? n->name : std::string();
  }

  // --- accesses ----------------------------------------------------------
  void access(const State& st, const ir::Node& at, const std::optional<Ptr>& where, long long size,
              const std::string& name) {
    if (!reporting_ || !where || size <= 0 || where->off < 0)
      return;
    const auto it = st.regions.find(where->region);
    if (it == st.regions.end())
      return;
    const Region& r = it->second;
    const long long end = where->off + size;
    if (r.unknown || r.checked < 2 || end <= r.checked || end <= r.assumed)
      return;
    // One report for each check.
    if (!reported_.insert({where->region, r.line}).second)
      return;
    ShortCheck out;
    out.read = at.loc;
    out.check.file = at.loc.file;
    out.check.line = r.line;
    out.pointer = name;
    out.checked = r.checked;
    out.needed = end;
    found_.push_back(std::move(out));
  }

  void forget(State& st, const Key& key) {
    st.pointers.erase(key);
    st.lengths.erase(key);
    if (key.second == -1) {
      for (auto it = st.pointers.lower_bound({key.first, 0});
           it != st.pointers.end() && it->first.first == key.first;)
        it = st.pointers.erase(it);
    }
  }

  void setPointer(State& st, const ir::Node& at, const Key& key, const std::optional<Ptr>& value) {
    forget(st, key);
    if (value) {
      st.pointers[key] = *value;
      return;
    }
    const int region = fresh(at, key);
    st.pointers[key] = {region, 0};
    st.regions[region] = {};
  }

  /// `p += k`, `p++`, `len -= k`.
  void step(State& st, const ir::Node& at, const ir::Node* target, std::optional<long long> by) {
    const auto key = keyOf(target);
    if (!key)
      return;
    const ir::Node* t = bare(target);
    if (const auto it = st.pointers.find(*key); it != st.pointers.end()) {
      const long long size = stepOf(t);
      if (by && size && std::llabs(*by) <= kMaxStep &&
          std::llabs(it->second.off + *by * size) <= kMaxStep)
        it->second.off += *by * size;
      else
        setPointer(st, at, *key, std::nullopt);
      return;
    }
    if (const auto it = st.lengths.find(*key); it != st.lengths.end()) {
      if (by && std::llabs(*by) <= kMaxStep && std::llabs(it->second.delta) <= kMaxStep)
        it->second.delta -= *by;
      else
        st.lengths.erase(it);
    }
  }

  /// What `tlen = len - 4` says is left, when `len` says it of a buffer.
  std::optional<Length> lengthOf(const State& st, const ir::Node* n) const {
    n = bare(n);
    if (!n)
      return std::nullopt;
    if (const auto key = keyOf(n)) {
      if (const auto it = st.lengths.find(*key); it != st.lengths.end())
        return it->second;
      return std::nullopt;
    }
    if (n->kind != K::Binary || n->kids.size() != 2 ||
        (n->opSpelling != "-" && n->opSpelling != "+"))
      return std::nullopt;
    // `caplen = snapend - p`: what is left from `p`.
    if (n->opSpelling == "-" && isPointer(bare(n->kids[0])) && stepOf(bare(n->kids[0])) == 1 &&
        namesEnd(nameOf(n->kids[0]))) {
      if (const auto p = pointerOf(st, n->kids[1]))
        return Length{p->region, p->off};
    }
    auto len = lengthOf(st, n->kids[0]);
    const auto k = constant(n->kids[1]);
    if (!len || !k || std::llabs(*k) > kMaxStep || std::llabs(len->delta) > kMaxStep)
      return std::nullopt;
    len->delta += n->opSpelling == "-" ? *k : -*k;
    return len;
  }

  void assign(State& st, const ir::Node& at, const ir::Node* target, const ir::Node* value) {
    const auto key = keyOf(target);
    if (!key)
      return;
    const ir::Node* t = bare(target);
    const bool pointer = t && t->type && t->type->isPointer;
    if (pointer) {
      setPointer(st, at, *key, value ? pointerOf(st, value) : std::nullopt);
      return;
    }
    const auto length = value ? lengthOf(st, value) : std::nullopt;
    forget(st, *key);
    if (length)
      st.lengths[*key] = *length;
  }

  /// The accesses and the changes of `n`, in the order they happen.
  void evaluate(State& st, const ir::Node* n) {
    if (!n || n->isUnevaluated)
      return;
    switch (n->kind) {
    case K::SizeOf:
      return;
    case K::Var:
      if (!n->kids.empty()) {
        evaluate(st, n->kids.back());
        const Key key{n->declId, -1};
        if (n->type && n->type->isPointer) {
          setPointer(st, *n, key, pointerOf(st, n->kids.back()));
        } else {
          const auto length = lengthOf(st, n->kids.back());
          forget(st, key);
          if (length)
            st.lengths[key] = *length;
        }
      } else if (n->type && n->type->isPointer) {
        forget(st, {n->declId, -1});
      }
      return;
    case K::Conditional:
      if (n->kids.size() == 3) {
        evaluate(st, n->kids[0]);
        State yes = st, no = st;
        refine(yes, n->kids[0], true);
        refine(no, n->kids[0], false);
        evaluate(yes, n->kids[1]);
        evaluate(no, n->kids[2]);
        return;
      }
      break;
    case K::Binary:
      if (n->kids.size() != 2)
        break;
      if (n->opSpelling == "&&" || n->opSpelling == "||") {
        evaluate(st, n->kids[0]);
        State after = st;
        refine(after, n->kids[0], n->opSpelling == "&&");
        evaluate(after, n->kids[1]);
        return;
      }
      if (n->opSpelling == "=") {
        evaluate(st, n->kids[1]);
        evaluateTarget(st, n->kids[0]);
        assign(st, *n, n->kids[0], n->kids[1]);
        return;
      }
      if (n->opSpelling == "+=" || n->opSpelling == "-=") {
        evaluate(st, n->kids[1]);
        evaluateTarget(st, n->kids[0]);
        auto by = constant(n->kids[1]);
        if (by && n->opSpelling == "-=")
          by = -*by;
        step(st, *n, n->kids[0], by);
        return;
      }
      if (n->opSpelling.size() >= 2 && n->opSpelling.back() == '=' && n->opSpelling != "==" &&
          n->opSpelling != "!=" && n->opSpelling != "<=" && n->opSpelling != ">=") {
        evaluate(st, n->kids[1]);
        evaluateTarget(st, n->kids[0]);
        step(st, *n, n->kids[0], std::nullopt);
        return;
      }
      break;
    case K::Unary:
      if (n->kids.empty())
        return;
      if (n->opSpelling == "++" || n->opSpelling == "--") {
        evaluateTarget(st, n->kids[0]);
        step(st, *n, n->kids[0], n->opSpelling == "++" ? 1 : -1);
        return;
      }
      if (n->opSpelling == "&") {
        evaluateTarget(st, n->kids[0]);
        return;
      }
      if (n->opSpelling == "*") {
        value(st, *n);
        return;
      }
      break;
    case K::ArraySubscript:
    case K::MemberRef:
      value(st, *n);
      return;
    case K::Call:
      call(st, *n);
      return;
    default:
      break;
    }
    for (const ir::Node* k : n->kids)
      evaluate(st, k);
  }

  /// An lvalue that is read: the access, then what its address is made of.
  void value(State& st, const ir::Node& n) {
    // An array or a record read as a whole is only its address here.
    const bool loads =
        n.type && !n.type->elementType && n.type->canonicalKind != ir::Type::Kind::Record;
    if (loads)
      access(st, n, addressOf(st, &n), n.type->sizeBytes, nameOf(&n));
    evaluateTarget(st, &n);
  }

  /// What computing the address of `n` evaluates: its pointers and indexes.
  void evaluateTarget(State& st, const ir::Node* n) {
    n = bare(n);
    if (!n)
      return;
    if (n->kind == K::MemberRef && !n->kids.empty()) {
      const ir::Node* of = bare(n->kids.front());
      if (isPointer(of))
        evaluate(st, of);
      else
        evaluateTarget(st, of);
      return;
    }
    if (n->kind == K::ArraySubscript && n->kids.size() == 2) {
      evaluate(st, n->kids[1]);
      const ir::Node* of = bare(n->kids[0]);
      if (isPointer(of))
        evaluate(st, of);
      else
        evaluateTarget(st, of);
      return;
    }
    if (n->kind == K::Unary && n->opSpelling == "*" && !n->kids.empty()) {
      evaluate(st, n->kids[0]);
      return;
    }
    // `this->x` written as `x`, and the like: nothing but what is under it. An
    // lvalue must not go back to evaluate(), which would bring it here again.
    if (n->kind == K::MemberRef || n->kind == K::ArraySubscript ||
        (n->kind == K::Unary && n->opSpelling == "*")) {
      for (const ir::Node* k : n->kids)
        evaluate(st, k);
    } else if (n->kind != K::DeclRef) {
      evaluate(st, n);
    }
  }

  long long helperReads(const ir::Node* callee) const {
    const auto it = callee ? helpers_.find(callee->declId) : helpers_.end();
    return it == helpers_.end() ? 0 : it->second;
  }

  void call(State& st, const ir::Node& n) {
    for (const ir::Node* k : n.kids)
      evaluate(st, k);
    const ir::Node* callee = n.kids.empty() ? nullptr : bare(n.kids.front());
    const std::string name = callee ? callee->name : std::string();
    const size_t args = n.kids.empty() ? 0 : n.kids.size() - 1;
    const bool copies =
        args >= 3 && (name == "memcpy" || name == "memmove" || name == "memcmp" ||
                      name == "__builtin_memcpy" || name == "__builtin_memmove" ||
                      name == "__builtin___memcpy_chk" || name == "__builtin___memmove_chk");
    if (copies) {
      if (const auto size = constant(n.kids[3])) {
        access(st, n, pointerOf(st, n.kids[2]), *size, nameOf(n.kids[2]));
        if (name == "memcmp")
          access(st, n, pointerOf(st, n.kids[1]), *size, nameOf(n.kids[1]));
      }
    } else if (const long long bytes = helperReads(callee)) {
      for (size_t i = 1; i < n.kids.size(); ++i) {
        if (const auto p = pointerOf(st, n.kids[i])) {
          access(st, n, p, bytes, nameOf(n.kids[i]));
          break;
        }
      }
    } else if (namesCheck(name)) {
      for (size_t i = 1; i < n.kids.size(); ++i) {
        if (const auto p = pointerOf(st, n.kids[i]))
          st.regions[p->region].unknown = true;
      }
    }
    // What gets the address of a variable may move it.
    for (size_t i = 1; i < n.kids.size(); ++i) {
      const ir::Node* a = bare(n.kids[i]);
      if (!a || a->kind != K::Unary || a->opSpelling != "&" || a->kids.empty())
        continue;
      if (const auto key = keyOf(a->kids[0])) {
        const ir::Node* v = bare(a->kids[0]);
        if (v && v->type && v->type->isPointer)
          setPointer(st, n, *key, std::nullopt);
        else
          forget(st, *key);
      }
    }
  }

  // --- checks ------------------------------------------------------------
  void sum(const State& st, const ir::Node* n, int sign, long long scale, Sum& out,
           int depth = 0) const {
    n = bare(n);
    if (!n || depth > 24) {
      out.other = true;
      return;
    }
    if (const auto k = constant(n)) {
      if (std::llabs(*k) > kMaxStep)
        out.other = true;
      else
        out.constant += sign * *k * scale;
      return;
    }
    if (const auto p = pointerOf(st, n)) {
      out.pointers.push_back({*p, sign});
      out.names.push_back({nameOf(n), sign});
      return;
    }
    if (n->kind == K::Binary && n->kids.size() == 2 &&
        (n->opSpelling == "+" || n->opSpelling == "-")) {
      const int second = n->opSpelling == "+" ? sign : -sign;
      // `end - 4` counts in elements of `end`, `(uintptr_t)end - 4` in bytes.
      const ir::Node* a = n->kids[0];
      const ir::Node* b = n->kids[1];
      sum(st, a, sign, isPointer(a) ? 1 : (isPointer(b) && stepOf(b) ? stepOf(b) : scale), out,
          depth + 1);
      sum(st, b, second, isPointer(b) ? 1 : (isPointer(a) && stepOf(a) ? stepOf(a) : scale), out,
          depth + 1);
      return;
    }
    if (const auto key = keyOf(n)) {
      if (const auto it = st.lengths.find(*key); it != st.lengths.end()) {
        out.lengths.push_back({it->second, sign});
        return;
      }
    }
    if (isPointer(n) || (n->type && n->type->elementType)) {
      out.ends += sign;
      out.names.push_back({nameOf(n), sign});
      return;
    }
    if ((n->kind == K::DeclRef || n->kind == K::MemberRef) && namesLength(n->name)) {
      out.unpaired += sign;
      return;
    }
    out.other = true;
  }

  /// The element size `n` counts in: a pointer, or a difference of two; else 0.
  static long long elementsOf(const ir::Node* n) {
    while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed) && n->kids.size() == 1)
      n = n->kids.front();
    if (!n)
      return 0;
    if (isPointer(n))
      return stepOf(n);
    if (n->kind == K::Binary && n->opSpelling == "-" && n->kids.size() == 2 &&
        isPointer(bare(n->kids[0])) && isPointer(bare(n->kids[1])))
      return stepOf(bare(n->kids[0]));
    return 0;
  }

  static void cover(Region& r, long long bytes, unsigned line) {
    if (bytes > r.checked) {
      r.checked = bytes;
      r.line = line;
    }
  }

  /// `low <= high` holds, or `low < high` when `strict`.
  void atMost(State& st, const ir::Node* low, const ir::Node* high, bool strict,
              unsigned line) const {
    Sum s;
    const ir::Node* l = bare(low);
    const ir::Node* h = bare(high);
    // Pointers compare, and differ, in elements: `p + 1 < end` says that a
    // whole element is there. Compared as integers they count bytes.
    const long long unit = std::max(1LL, std::max(elementsOf(low), elementsOf(high)));
    sum(st, h, 1, isPointer(bare(high)) || !elementsOf(low) ? 1 : unit, s);
    sum(st, l, -1, isPointer(bare(low)) || !elementsOf(high) ? 1 : unit, s);
    // Now `s >= 0`, or `s >= unit`.
    const long long need = -s.constant + (strict ? unit : 0);
    const auto unknown = [&] {
      for (const auto& [p, sign] : s.pointers) {
        (void)sign;
        st.regions[p.region].unknown = true;
      }
      for (const auto& [len, sign] : s.lengths) {
        (void)sign;
        st.regions[len.region].unknown = true;
      }
    };
    // `end - p >= need`: the position is on the small side.
    if (s.lengths.empty() && !s.other && !s.unpaired) {
      if (s.pointers.size() == 1 && s.pointers[0].second == -1 && s.ends == 1) {
        const Ptr p = s.pointers[0].first;
        Region& r = st.regions[p.region];
        const bool end = std::any_of(s.names.begin(), s.names.end(), [](const auto& n) {
          return n.second == 1 && namesEnd(n.first);
        });
        if (end)
          cover(r, p.off + need, line);
        else
          r.assumed = std::max(r.assumed, p.off + need);
        return;
      }
      // Both tracked: `p + 4 <= ep`.
      if (s.pointers.size() == 2 && s.ends == 0 && s.pointers[0].second == 1 &&
          s.pointers[1].second == -1 && s.pointers[0].first.region != s.pointers[1].first.region) {
        const Ptr p = s.pointers[1].first;
        const Ptr e = s.pointers[0].first;
        if (namesEnd(s.names[0].first) && !namesEnd(s.names[1].first) && e.off == 0)
          cover(st.regions[p.region], p.off + need, line);
        else
          unknown();
        return;
      }
      if (s.pointers.empty())
        return;
      // Two places in one buffer say nothing about its end.
      if (s.pointers.size() == 2 && s.ends == 0 &&
          s.pointers[0].first.region == s.pointers[1].first.region)
        return;
      // `p >= start` bounds it from below.
      if (s.pointers.size() == 1 && s.pointers[0].second == 1)
        return;
      unknown();
      return;
    }
    // `len >= need`.
    if (s.pointers.empty() && s.ends == 0 && !s.other && !s.unpaired && s.lengths.size() == 1) {
      const auto [len, sign] = s.lengths[0];
      if (sign == 1)
        cover(st.regions[len.region], len.delta + need, line);
      return;
    }
    // A length of an unknown buffer may be of any of them.
    if (s.pointers.empty() && s.ends == 0 && s.lengths.empty() && s.unpaired == 1 && !s.other) {
      for (const auto& [key, p] : st.pointers) {
        (void)key;
        Region& r = st.regions[p.region];
        r.assumed = std::max(r.assumed, p.off + std::min(need, kMaxStep));
      }
      return;
    }
    unknown();
  }

  void refine(State& st, const ir::Node* cond, bool holds) const {
    cond = bare(cond);
    if (!cond)
      return;
    if (cond->kind == K::Unary && cond->opSpelling == "!" && !cond->kids.empty()) {
      refine(st, cond->kids[0], !holds);
      return;
    }
    if (cond->kind == K::Call) {
      // `if (!fits(p, n))`: what the callee knows is unknown here.
      for (size_t i = 1; i < cond->kids.size(); ++i) {
        if (const auto p = pointerOf(st, cond->kids[i]))
          st.regions[p->region].unknown = true;
      }
      return;
    }
    if (cond->kind != K::Binary || cond->kids.size() != 2)
      return;
    const std::string& op = cond->opSpelling;
    const ir::Node* a = cond->kids[0];
    const ir::Node* b = cond->kids[1];
    const unsigned line = cond->loc.line;
    if (op == "&&" || op == "||") {
      if ((op == "&&") == holds) {
        refine(st, a, holds);
        refine(st, b, holds);
      }
      return;
    }
    if (op == "<" || op == "<=" || op == ">" || op == ">=") {
      const bool less = op[0] == '<';
      const bool strict = op.size() == 1;
      // Not `a < b` is `b <= a`.
      const ir::Node* low = less == holds ? a : b;
      const ir::Node* high = less == holds ? b : a;
      atMost(st, low, high, holds ? strict : !strict, line);
      return;
    }
    if ((op == "==" && holds) || (op == "!=" && !holds)) {
      atMost(st, a, b, false, line);
      atMost(st, b, a, false, line);
      return;
    }
    // `check(p) != 0`
    for (const ir::Node* side : {a, b}) {
      const ir::Node* c = bare(side);
      if (c && c->kind == K::Call)
        refine(st, c, holds);
    }
  }

  // --- the function ------------------------------------------------------
  State entry();
  bool join(State& into, const State& from, unsigned block);

  const ir::Node& function_;
  const ReadSizes& helpers_;
  std::set<int> locals_; ///< parameters and local variables
  std::map<std::tuple<int, int, int>, int> regionIds_;
  int next_ = 1;
  bool reporting_ = false;
  bool afterwards_ = false; ///< the steps of the expression looked at are made
  std::set<std::pair<int, unsigned>> reported_;
  std::vector<ShortCheck> found_;
};

State Analysis::entry() {
  State st;
  std::vector<const ir::Node*> buffers, lengths;
  for (const ir::Node* k : function_.kids) {
    if (!k || k->kind != K::ParmVar || k->declId < 0 || !k->type)
      continue;
    locals_.insert(k->declId);
    if (k->type->isPointer) {
      const int region = fresh(*k, {k->declId, -1});
      st.pointers[{k->declId, -1}] = {region, 0};
      st.regions[region] = {};
      const ir::Type* to = k->type->pointee;
      // Not `void*`: that is a context as often as it is bytes.
      if (to && to->sizeBytes == 1 && !namesEnd(k->name))
        buffers.push_back(k);
    } else if (namesByteCount(k->name) && k->type->sizeBytes >= 2) {
      lengths.push_back(k);
    }
  }
  // `(const u_char *p, u_int length)`.
  if (buffers.size() == 1 && lengths.size() == 1)
    st.lengths[{lengths[0]->declId, -1}] = {st.pointers[{buffers[0]->declId, -1}].region, 0};
  return st;
}

/// Meet `from` into `into`; true when `into` changed.
bool Analysis::join(State& into, const State& from, unsigned block) {
  State out;
  const auto regionIn = [](const State& st, int region) {
    const auto it = st.regions.find(region);
    return it == st.regions.end() ? Region{} : it->second;
  };
  const auto meet = [](const Region& a, const Region& b) {
    Region r;
    r.checked = std::min(a.checked, b.checked);
    r.line = a.checked <= b.checked ? a.line : b.line;
    r.assumed = std::max(a.assumed, b.assumed);
    r.unknown = a.unknown || b.unknown;
    return r;
  };
  // (region, offset) of each side → the region of the join.
  std::map<std::pair<int, long long>, int> ofInto, ofFrom;
  for (const auto& [key, a] : into.pointers) {
    const auto it = from.pointers.find(key);
    if (it == from.pointers.end())
      continue;
    const Ptr b = it->second;
    if (a == b) {
      out.pointers[key] = a;
      out.regions[a.region] = meet(regionIn(into, a.region), regionIn(from, b.region));
      continue;
    }
    // Different places: a buffer of its own, holding what both have left.
    const auto id = std::make_tuple(-2 - static_cast<int>(block), key.first, key.second);
    const auto [at, added] = regionIds_.emplace(id, next_);
    if (added)
      ++next_;
    const auto rest = [](Region r, long long off) {
      r.checked = std::max(0LL, r.checked - off);
      r.assumed = std::max(0LL, r.assumed - off);
      return r;
    };
    out.pointers[key] = {at->second, 0};
    ofInto[{a.region, a.off}] = at->second;
    ofFrom[{b.region, b.off}] = at->second;
    out.regions[at->second] =
        meet(rest(regionIn(into, a.region), a.off), rest(regionIn(from, b.region), b.off));
  }
  for (const auto& [key, len] : into.lengths) {
    const auto it = from.lengths.find(key);
    if (it == from.lengths.end())
      continue;
    const Length other = it->second;
    if (other == len) {
      out.lengths[key] = len;
      if (!out.regions.count(len.region))
        out.regions[len.region] = meet(regionIn(into, len.region), regionIn(from, len.region));
      continue;
    }
    // The count moved with the pointer: it says the same of the new start.
    for (const auto& [at, joined] : ofInto) {
      if (at.first != len.region)
        continue;
      const long long left = len.delta - at.second;
      const bool same = std::any_of(ofFrom.begin(), ofFrom.end(), [&](const auto& f) {
        return f.second == joined && f.first.first == other.region &&
               other.delta - f.first.second == left;
      });
      if (same) {
        out.lengths[key] = {joined, left};
        break;
      }
    }
  }
  if (out == into)
    return false;
  into = std::move(out);
  return true;
}

std::vector<ShortCheck> Analysis::run() {
  // The CFG is only read.
  const auto cfg = midend::buildCfg(const_cast<ir::Node*>(&function_));
  if (!cfg || cfg->blocks.empty() || cfg->blocks.size() > kMaxBlocks)
    return {};
  std::function<void(const ir::Node&)> declared = [&](const ir::Node& n) {
    if (n.kind == K::Var && n.declId >= 0 && !n.hasStaticStorage)
      locals_.insert(n.declId);
    for (const ir::Node* k : n.kids) {
      if (k)
        declared(*k);
    }
  };
  declared(function_);

  std::map<unsigned, size_t> index;
  for (size_t i = 0; i < cfg->blocks.size(); ++i)
    index[cfg->blocks[i].id] = i;
  std::vector<std::optional<State>> in(cfg->blocks.size());
  in[0] = entry();

  const auto leave = [&](const midend::CfgBlock& b, State st) {
    for (const ir::Node* s : b.stmts)
      evaluate(st, s);
    if (b.cond)
      evaluate(st, b.cond);
    return st;
  };
  std::deque<size_t> todo{0};
  std::set<size_t> queued{0};
  size_t budget = cfg->blocks.size() * 16 + 64;
  while (!todo.empty()) {
    if (!budget--)
      return {};
    const size_t at = todo.front();
    todo.pop_front();
    queued.erase(at);
    const midend::CfgBlock& b = cfg->blocks[at];
    const State out = leave(b, *in[at]);
    for (const midend::CfgEdge& e : b.succs) {
      const auto found = index.find(e.target);
      if (found == index.end())
        continue;
      State next = out;
      if (b.cond && (e.kind == midend::EdgeKind::True || e.kind == midend::EdgeKind::False)) {
        afterwards_ = true;
        refine(next, b.cond, e.kind == midend::EdgeKind::True);
        afterwards_ = false;
      }
      const size_t to = found->second;
      bool changed = false;
      if (!in[to]) {
        in[to] = std::move(next);
        changed = true;
      } else {
        changed = join(*in[to], next, e.target);
      }
      if (changed && queued.insert(to).second)
        todo.push_back(to);
    }
  }
  reporting_ = true;
  for (size_t i = 0; i < cfg->blocks.size(); ++i) {
    if (in[i])
      (void)leave(cfg->blocks[i], *in[i]);
  }
  std::sort(found_.begin(), found_.end(), [](const ShortCheck& a, const ShortCheck& b) {
    return std::tie(a.read.line, a.read.col) < std::tie(b.read.line, b.read.col);
  });
  return std::move(found_);
}

} // namespace

ReadSizes readSizes(const std::vector<ir::Node*>& functions) {
  ReadSizes out;
  for (const ir::Node* fn : functions) {
    if (const long long bytes = fn && fn->declId >= 0 ? bytesAlwaysRead(*fn) : 0)
      out.emplace(fn->declId, bytes);
  }
  return out;
}

std::vector<ShortCheck> readsPastChecks(const ir::Node& function, const ReadSizes& helpers) {
  return Analysis(function, helpers).run();
}

} // namespace kagami::checkers
