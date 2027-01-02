// src/kagami/checkers/checked_bytes.cpp — T-96. A forward analysis of each
// function: what the checks on a path say its pointers hold, against what the
// accesses take. Pointers are followed by constant steps only; a pointer set
// from anything else, or checked against an unknown extent, is left alone.
// T-101: also bytes read before they are checked, and a byte read right after
// the loop that stops at the end of its buffer (no flow analysis for that one).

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
  /// A check said that a variable counts the bytes (`p + len <= end`), so
  /// only tests of such a count say how far a read may go.
  bool sized = false;
  bool tested = false; ///< `checked` is what a test of the count says
  /// `checked` comes from the condition of a loop: one byte of it may well
  /// stand for the whole stride.
  bool looped = false;
  /// A read of bytes [earlyAt, early) made before any check of the buffer;
  /// negative: not looked for. Carried along, but no reason to go round again:
  /// that would use up the budget of a large function.
  long long early = 0;
  long long earlyAt = 0;
  /// The same of the first byte.
  ir::SourceLocation first{};
  ir::SourceLocation read{};
  std::string name{};
  bool operator==(const Region& o) const {
    return checked == o.checked && assumed == o.assumed && unknown == o.unknown && line == o.line &&
           sized == o.sized && tested == o.tested && looped == o.looped;
  }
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

bool isLoop(const ir::Node* n) {
  return n && (n->kind == K::While || n->kind == K::For || n->kind == K::DoWhile);
}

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

/// Whether the statement runs from top to bottom and leaves `parameter` where
/// it points: no branch, no other callee that gets it.
bool straight(const ir::Node& n, int parameter) {
  switch (n.kind) {
  case K::Conditional:
  case K::If:
  case K::Switch:
  case K::While:
  case K::For:
  case K::DoWhile:
  case K::Goto:
  case K::Label:
    return false;
  case K::Binary:
    if (n.opSpelling == "&&" || n.opSpelling == "||")
      return false;
    if (!n.opSpelling.empty() && n.opSpelling.back() == '=' && n.opSpelling != "==" &&
        n.opSpelling != "!=" && n.opSpelling != "<=" && n.opSpelling != ">=" && !n.kids.empty()) {
      const ir::Node* to = bare(n.kids[0]);
      if (to && to->kind == K::DeclRef && to->declId == parameter)
        return false;
    }
    break;
  case K::Unary:
    if ((n.opSpelling == "++" || n.opSpelling == "--" || n.opSpelling == "&") && !n.kids.empty()) {
      const ir::Node* of = bare(n.kids[0]);
      if (of && of->kind == K::DeclRef && of->declId == parameter)
        return false;
    }
    if (n.opSpelling == "&")
      return true; // an address, not a load
    break;
  case K::Call: {
    const std::string name = n.kids.empty() || !bare(n.kids[0]) ? "" : bare(n.kids[0])->name;
    const bool copy = name == "memcpy" || name == "memmove" || name == "__builtin_memcpy" ||
                      name == "__builtin___memcpy_chk";
    for (size_t i = 1; i < n.kids.size() && !copy; ++i) {
      const ir::Node* a = bare(n.kids[i]);
      if (a && a->kind == K::DeclRef && a->declId == parameter)
        return false;
    }
    break;
  }
  default:
    break;
  }
  return std::all_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return !k || straight(*k, parameter); });
}

/// The bytes a small function always reads through its only pointer parameter:
/// its body runs from top to bottom (a load of a big-endian number and the
/// like). 0: not such a function, or none that are certain.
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
  if (parameter < 0 || !body || body->kids.empty() || body->kids.size() > 12)
    return 0;
  // An early `return` would make what follows it conditional.
  for (size_t i = 0; i < body->kids.size(); ++i) {
    const ir::Node* k = body->kids[i];
    if (!k || (k->kind == K::Return && i + 1 != body->kids.size()) || !straight(*k, parameter))
      return 0;
  }
  long long bytes = 0;
  const std::function<void(const ir::Node&)> visit = [&](const ir::Node& n) {
    if (n.kind == K::SizeOf || n.isUnevaluated || (n.kind == K::Unary && n.opSpelling == "&"))
      return;
    if (n.kind == K::Call && n.kids.size() == 4) {
      const ir::Node* callee = bare(n.kids[0]);
      const ir::Node* count = bare(n.kids[3]);
      if (callee && callee->name.find("mem") != std::string::npos && count) {
        const auto at = offsetFrom(n.kids[2], parameter);
        const auto size = count->kind == K::SizeOf ? count->sizeValue : count->intValue;
        if (at && size && *size > 0 && *size < kMaxStep)
          bytes = std::max(bytes, *at + *size);
      }
    }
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
  return bytes;
}

/// An expression as a sum: tracked pointers, ends of buffers, lengths, a
/// constant, and anything else.
struct Sum {
  std::vector<std::pair<Ptr, int>> pointers; ///< with its sign
  int ends = 0;                              ///< untracked pointers, signed
  std::vector<std::pair<Length, int>> lengths;
  std::vector<std::pair<std::string, int>> names; ///< of the tracked pointers
  int unpaired = 0;                               ///< lengths of no known buffer
  std::vector<std::pair<Key, int>> counts;        ///< the variables among them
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
  void access(State& st, const ir::Node& at, const std::optional<Ptr>& where, long long size,
              const std::string& name) {
    if (!where || size <= 0 || where->off < 0)
      return;
    const auto it = st.regions.find(where->region);
    if (it == st.regions.end())
      return;
    Region& r = it->second;
    const long long end = where->off + size;
    const bool unchecked = !r.unknown && !r.sized && !r.checked && !r.assumed;
    if (where->off == 0 && unchecked && !r.first.line) {
      r.first = at.loc;
      r.name = name;
    }
    // The second byte or a later one, with nothing checked so far.
    if (where->off > 0 && unchecked && !r.early) {
      r.early = end;
      r.earlyAt = where->off;
      r.read = at.loc;
      r.name = name;
    }
    if (!reporting_ || r.unknown || (r.sized && !r.tested) || r.checked < 1 ||
        (r.checked < 2 && r.looped) || end <= r.checked || end <= r.assumed)
      return;
    report(ShortCheck::Why::PastCheck, where->region, at.loc, r.line, name, r.checked, end);
  }

  void report(ShortCheck::Why why, int region, const ir::SourceLocation& read, unsigned check,
              const std::string& name, long long checked, long long needed) {
    // One report for each check.
    if (!reported_.insert({region, check}).second)
      return;
    ShortCheck out;
    out.why = why;
    out.read = read;
    out.check.file = read.file;
    out.check.line = check;
    out.pointer = name;
    out.checked = checked;
    out.needed = needed;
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

  /// The pointer got a value made by a step of unknown size from another one:
  /// what that one was checked for may cover it.
  static void movedByUnknown(State& st, const Key& key) {
    if (const auto it = st.pointers.find(key); it != st.pointers.end()) {
      Region& r = st.regions[it->second.region];
      r.early = -1;
    }
  }

  void assignPointer(State& st, const ir::Node& at, const Key& key, const ir::Node* value) {
    const auto known = value ? pointerOf(st, value) : std::nullopt;
    setPointer(st, at, key, known);
    const ir::Node* v = bare(value);
    if (!known && v &&
        ((v->kind == K::Binary && (v->opSpelling == "+" || v->opSpelling == "-")) ||
         (v->kind == K::Unary && v->opSpelling == "&")))
      movedByUnknown(st, key);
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
      else {
        setPointer(st, at, *key, std::nullopt);
        movedByUnknown(st, *key);
      }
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
      assignPointer(st, at, *key, value);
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
          assignPointer(st, *n, key, n->kids.back());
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

  /// Looks at the bytes and says nothing of how many there are.
  bool onlyReads(const ir::Node& call) const {
    const ir::Node* callee = call.kids.empty() ? nullptr : bare(call.kids.front());
    if (!callee)
      return false;
    if (helperReads(callee))
      return true;
    static const std::set<std::string> library{
        "memcmp",           "strncmp",  "strcmp",  "strcasecmp", "strncasecmp",
        "memchr",           "strchr",   "strrchr", "strstr",     "isalpha",
        "isdigit",          "isalnum",  "isspace", "isprint",    "isupper",
        "islower",          "isxdigit", "ispunct", "iscntrl",    "isgraph",
        "__builtin_memcmp", "ntohs",    "ntohl",   "htons",      "htonl"};
    return library.count(callee->name) != 0;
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
      if (const auto key = keyOf(n))
        out.counts.push_back({*key, sign});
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

  /// A check at `line` says that the bytes [from, bytes) are there.
  void cover(State& st, int region, long long from, long long bytes, unsigned line) {
    Region& r = st.regions[region];
    // It covers what was already read: the check came too late.
    if (r.early > 0 && from <= r.earlyAt && r.earlyAt < bytes) {
      if (reporting_ && guarding_ && !r.unknown)
        report(ShortCheck::Why::BeforeCheck, region, r.read, line, r.name, bytes, r.early);
    }
    // The first byte: only where the test is whether there is one at all, or
    // stands in the condition that reads it.
    // The read stands between the `if` and this part of its condition.
    const bool sameCondition = branch_ && r.first.offset > branch_->loc.offset;
    if (r.first.line && from == 0 && bytes > 0 && (bytes == 1 || sameCondition)) {
      if (reporting_ && guarding_ && !r.unknown)
        report(ShortCheck::Why::BeforeCheck, region, r.first, line, r.name, bytes, 1);
    }
    if (bytes > 0) {
      r.early = 0;
      r.earlyAt = 0;
      r.read = {};
      r.first = {};
      r.name.clear();
    }
    if (bytes > r.checked) {
      r.checked = bytes;
      r.line = line;
      r.looped = looping_;
    }
  }

  /// `low <= high` holds, or `low < high` when `strict`.
  void atMost(State& st, const ir::Node* low, const ir::Node* high, bool strict, unsigned line) {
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
          cover(st, p.region, p.off, p.off + need, line);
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
          cover(st, p.region, p.off, p.off + need, line);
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
      if (sign == 1) {
        Region& r = st.regions[len.region];
        r.tested = r.tested || (r.sized && len.delta + need >= r.checked);
        cover(st, len.region, len.delta, len.delta + need, line);
      }
      return;
    }
    // `p + len <= end`: `len` counts the bytes from `p`.
    if (sizeFrom(st, s, need))
      return;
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

  bool sizeFrom(State& st, const Sum& s, long long need) const {
    if (s.other || need < 0 || need > kMaxStep)
      return false;
    const Ptr* p = nullptr;
    int ends = s.ends;
    for (size_t i = 0; i < s.pointers.size(); ++i) {
      const auto& [at, sign] = s.pointers[i];
      if (sign == -1 && !p)
        p = &at;
      else if (sign == 1 && at.off == 0 && namesEnd(s.names[i].first))
        ++ends;
      else
        return false;
    }
    if (!p || ends != 1 || p->off < 0)
      return false;
    if (s.lengths.size() == 1 && !s.unpaired) {
      // Already known as the count of these bytes.
      if (s.lengths[0].second != -1 || s.lengths[0].first.region != p->region)
        return false;
    } else if (s.lengths.empty() && s.unpaired == -1 && s.counts.size() == 1 &&
               s.counts[0].second == -1) {
      st.lengths[s.counts[0].first] = {p->region, p->off + need};
    } else {
      return false;
    }
    st.regions[p->region].sized = true;
    return true;
  }

  /// The count of bytes is not 0, so one is there.
  void some(State& st, const Key& key, unsigned line) {
    const Length len = st.lengths.at(key);
    cover(st, len.region, len.delta, len.delta + 1, line);
  }

  void refine(State& st, const ir::Node* cond, bool holds) {
    cond = bare(cond);
    if (!cond)
      return;
    if (cond->kind == K::Unary && cond->opSpelling == "!" && !cond->kids.empty()) {
      refine(st, cond->kids[0], !holds);
      return;
    }
    if (cond->kind == K::Call) {
      // `if (!fits(p, n))`: what the callee knows is unknown here.
      if (onlyReads(*cond))
        return;
      for (size_t i = 1; i < cond->kids.size(); ++i) {
        if (const auto p = pointerOf(st, cond->kids[i]))
          st.regions[p->region].unknown = true;
      }
      return;
    }
    // `if (!len) return;`: there is a first byte.
    if (const auto key = keyOf(cond); key && st.lengths.count(*key)) {
      if (holds)
        some(st, *key, cond->loc.line);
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
      // Which of the known lengths it is, not a guard of what was read.
      const bool guarding = std::exchange(guarding_, false);
      atMost(st, a, b, false, line);
      atMost(st, b, a, false, line);
      guarding_ = guarding;
      return;
    }
    // `len != 0`.
    for (int i = 0; i < 2 && (op == "==" || op == "!="); ++i) {
      const auto key = keyOf(cond->kids[i]);
      if (key && st.lengths.count(*key) && constant(cond->kids[1 - i]) == 0) {
        some(st, *key, line);
        return;
      }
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
  bool afterwards_ = false;          ///< the steps of the expression looked at are made
  bool guarding_ = false;            ///< the condition looked at is that of an `if`
  bool looping_ = false;             ///< the condition looked at is that of a loop
  const ir::Node* branch_ = nullptr; ///< the `if` whose condition is looked at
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
    r.sized = a.sized || b.sized;
    r.tested = a.tested && b.tested;
    r.looped = a.checked <= b.checked ? a.looped : b.looped;
    const Region& early = a.early ? a : b;
    r.early = early.early;
    r.earlyAt = early.earlyAt;
    r.read = early.read;
    r.first = a.first.line ? a.first : b.first;
    r.name = early.early ? early.name : a.first.line ? a.name : b.name;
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
      r.early = std::min(r.early, 0LL);
      r.first = {};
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
        looping_ = isLoop(b.branch);
        refine(next, b.cond, e.kind == midend::EdgeKind::True);
        looping_ = false;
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
    if (!in[i])
      continue;
    const midend::CfgBlock& b = cfg->blocks[i];
    const State out = leave(b, *in[i]);
    if (!b.cond)
      continue;
    // A loop condition is no late check: the body was meant to run first.
    afterwards_ = true;
    guarding_ = b.branch && b.branch->kind == K::If;
    branch_ = guarding_ ? b.branch : nullptr;
    for (const bool holds : {true, false}) {
      State next = out;
      refine(next, b.cond, holds);
    }
    afterwards_ = false;
    guarding_ = false;
    branch_ = nullptr;
  }
  std::sort(found_.begin(), found_.end(), [](const ShortCheck& a, const ShortCheck& b) {
    return std::tie(a.read.line, a.read.col) < std::tie(b.read.line, b.read.col);
  });
  return std::move(found_);
}

// --- after a loop ------------------------------------------------------------
// `while (p < end && *p != x) p++;` and then `*p`: the loop may have stopped
// because there is no byte left. Only byte data, not strings of `char`, and only
// bounds that are pointers to the end of a buffer.

/// `p`, or `p + i`; `index` is -1 without one.
struct Cursor {
  int pointer = -1;
  int index = -1;
};

int variableOf(const ir::Node* n) {
  n = bare(n);
  return n && n->kind == K::DeclRef ? n->declId : -1;
}

bool isByteData(const ir::Node* n) {
  return isPointer(n) && n->type->pointee &&
         n->type->pointee->canonicalKind == ir::Type::Kind::UChar;
}

std::optional<Cursor> cursorOf(const ir::Node* n) {
  n = bare(n);
  if (!n)
    return std::nullopt;
  if (n->kind == K::DeclRef && isByteData(n))
    return Cursor{n->declId, -1};
  if (n->kind == K::Binary && n->opSpelling == "+" && n->kids.size() == 2 &&
      isByteData(bare(n->kids[0]))) {
    const int p = variableOf(n->kids[0]), i = variableOf(n->kids[1]);
    if (p >= 0 && i >= 0)
      return Cursor{p, i};
  }
  return std::nullopt;
}

/// The element `n` reads: `*p`, `*p++`, `p[3]`, `p[i]`, and how far from the cursor.
std::optional<std::pair<Cursor, long long>> elementOf(const ir::Node& n) {
  const auto number = [](const ir::Node* k) -> std::optional<long long> {
    k = bare(k);
    if (k && (k->kind == K::IntegerLiteral || k->kind == K::CharacterLiteral))
      return k->intValue;
    return std::nullopt;
  };
  const auto at = [&](const ir::Node* pointer,
                      const ir::Node* index) -> std::optional<std::pair<Cursor, long long>> {
    if (!isByteData(pointer) || pointer->kind != K::DeclRef)
      return std::nullopt;
    if (const auto k = number(index))
      return std::make_pair(Cursor{pointer->declId, -1}, *k);
    const int i = variableOf(index);
    if (i < 0)
      return std::nullopt;
    return std::make_pair(Cursor{pointer->declId, i}, 0LL);
  };
  if (n.kind == K::ArraySubscript && n.kids.size() == 2)
    return at(bare(n.kids[0]), n.kids[1]);
  if (n.kind != K::Unary || n.opSpelling != "*" || n.kids.empty())
    return std::nullopt;
  const ir::Node* e = bare(n.kids[0]);
  if (!e)
    return std::nullopt;
  if (e->kind == K::Unary && (e->opSpelling == "++" || e->opSpelling == "--") && !e->kids.empty() &&
      !isPrefix(*e))
    e = bare(e->kids[0]);
  if (e && e->kind == K::DeclRef && isByteData(e))
    return std::make_pair(Cursor{e->declId, -1}, 0LL);
  if (e && e->kind == K::Binary && e->kids.size() == 2 && isByteData(bare(e->kids[0]))) {
    if (e->opSpelling == "+")
      return at(bare(e->kids[0]), e->kids[1]);
    if (const auto k = number(e->kids[1]); k && e->opSpelling == "-")
      return std::make_pair(Cursor{variableOf(e->kids[0]), -1}, -*k);
  }
  return std::nullopt;
}

bool mentions(const ir::Node* n, int declId) {
  if (!n)
    return false;
  if (n->kind == K::DeclRef && n->declId == declId)
    return true;
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return mentions(k, declId); });
}

/// The end of a buffer by its name; `last` may well be the last element.
bool isEndOfBuffer(const ir::Node* n, bool exclusive) {
  n = bare(n);
  if (!n)
    return false;
  if (n->kind == K::Binary && n->opSpelling == "+" && n->kids.size() == 2) {
    const ir::Node* count = bare(n->kids[1]);
    return count && namesByteCount(count->name) && isPointer(bare(n->kids[0]));
  }
  if (!isPointer(n) || n->name.empty())
    return false;
  const std::string name = lower(n->name);
  if (exclusive && name.find("last") != std::string::npos)
    return false;
  return namesEnd(n->name) || name.find("max") != std::string::npos;
}

bool reads(const ir::Node* n, const Cursor& c) {
  if (!n || n->kind == K::SizeOf)
    return false;
  if (const auto e = elementOf(*n))
    if (e->first.pointer == c.pointer && e->first.index == c.index && e->second == 0)
      return true;
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return reads(k, c); });
}

bool changes(const ir::Node* n, const Cursor& c) {
  if (!n)
    return false;
  const bool step = n->kind == K::Unary && (n->opSpelling == "++" || n->opSpelling == "--");
  const bool assign = n->kind == K::Binary && !n->opSpelling.empty() &&
                      n->opSpelling.back() == '=' && n->opSpelling != "==" &&
                      n->opSpelling != "!=" && n->opSpelling != "<=" && n->opSpelling != ">=";
  if ((step || assign) && !n->kids.empty()) {
    const int v = variableOf(n->kids[0]);
    if (v >= 0 && (v == c.pointer || v == c.index))
      return true;
  }
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return changes(k, c); });
}

void conjuncts(const ir::Node* n, std::vector<const ir::Node*>& out) {
  n = bare(n);
  if (!n)
    return;
  if (n->kind == K::Binary && n->opSpelling == "&&" && n->kids.size() == 2) {
    conjuncts(n->kids[0], out);
    conjuncts(n->kids[1], out);
    return;
  }
  out.push_back(n);
}

/// The variable a part of a condition asks whether any are left of: `n`,
/// `n > 0`, `n != 0`.
int remaining(const ir::Node* n) {
  n = bare(n);
  if (n && n->kind == K::Binary && n->kids.size() == 2) {
    for (int side = 0; side < 2; ++side) {
      const ir::Node* zero = bare(n->kids[1 - side]);
      if (!zero || zero->kind != K::IntegerLiteral || zero->intValue != 0)
        continue;
      if (n->opSpelling == "!=" || n->opSpelling == (side ? "<" : ">"))
        return remaining(n->kids[side]);
    }
    return -1;
  }
  return n && n->kind == K::DeclRef && n->type && !n->type->isPointer && namesByteCount(n->name)
             ? n->declId
             : -1;
}

/// Whether `n` makes the variable larger or smaller by one.
bool steps(const ir::Node* n, int declId, const char* op) {
  if (!n)
    return false;
  if (n->kind == K::Unary && n->opSpelling == op && !n->kids.empty() &&
      variableOf(n->kids[0]) == declId)
    return true;
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return steps(k, declId, op); });
}

/// The byte pointer a part of the condition reads at: `*p`.
std::optional<Cursor> scanned(const ir::Node* n) {
  if (!n || n->kind == K::SizeOf)
    return std::nullopt;
  if (const auto e = elementOf(*n); e && e->first.index < 0 && e->second == 0)
    return e->first;
  for (const ir::Node* k : n->kids)
    if (const auto c = scanned(k))
      return c;
  return std::nullopt;
}

/// `while (left && *p != x) { p++; left--; }`: the count keeps the cursor
/// inside, and the loop may stop with none left.
std::optional<Cursor> countedScan(const ir::Node& loop, const ir::Node* condition, int& count) {
  std::vector<const ir::Node*> parts;
  conjuncts(condition, parts);
  for (const ir::Node* bound : parts) {
    count = remaining(bound);
    if (count < 0 || !steps(&loop, count, "--"))
      continue;
    for (const ir::Node* other : parts) {
      const auto c = other == bound ? std::nullopt : scanned(other);
      if (c && steps(&loop, c->pointer, "++") && !changes(condition, *c))
        return c;
    }
  }
  return std::nullopt;
}

/// `while (i < len && s[i] != c) i++;`: `len` counts the bytes of `s`.
std::optional<Cursor> indexedScan(const ir::Node& loop, const ir::Node* condition, int& count) {
  std::vector<const ir::Node*> parts;
  conjuncts(condition, parts);
  for (const ir::Node* bound : parts) {
    if (bound->kind != K::Binary || bound->kids.size() != 2 ||
        (bound->opSpelling != "<" && bound->opSpelling != ">"))
      continue;
    const int side = bound->opSpelling == "<" ? 0 : 1;
    const int i = variableOf(bound->kids[side]);
    const ir::Node* of = bare(bound->kids[1 - side]);
    if (i < 0 || !of || of->kind != K::DeclRef || !namesByteCount(of->name) ||
        !steps(&loop, i, "++"))
      continue;
    const std::function<std::optional<Cursor>(const ir::Node*)> at =
        [&](const ir::Node* n) -> std::optional<Cursor> {
      if (!n || n->kind == K::SizeOf)
        return std::nullopt;
      if (const auto e = elementOf(*n); e && e->first.index == i && e->second == 0)
        return e->first;
      for (const ir::Node* k : n->kids)
        if (const auto c = at(k))
          return c;
      return std::nullopt;
    };
    for (const ir::Node* other : parts) {
      const auto c = other == bound ? std::nullopt : at(other);
      if (c && !changes(condition, *c)) {
        count = of->declId;
        return c;
      }
    }
  }
  return std::nullopt;
}

/// The cursor a condition keeps inside its buffer while it reads there.
std::optional<Cursor> boundedScan(const ir::Node* condition) {
  std::vector<const ir::Node*> parts;
  conjuncts(condition, parts);
  for (const ir::Node* bound : parts) {
    if (bound->kind != K::Binary || bound->kids.size() != 2)
      continue;
    const std::string& op = bound->opSpelling;
    if (op != "<" && op != "<=" && op != ">" && op != ">=" && op != "!=")
      continue;
    const bool exclusive = op == "<" || op == ">" || op == "!=";
    for (int side = 0; side < 2; ++side) {
      // The position is on the small side.
      if (op != "!=" && (op[0] == '<') != (side == 0))
        continue;
      const auto c = cursorOf(bound->kids[side]);
      const ir::Node* end = bound->kids[1 - side];
      if (!c || !isEndOfBuffer(end, exclusive) || mentions(end, c->pointer))
        continue;
      const bool scans = std::any_of(parts.begin(), parts.end(), [&](const ir::Node* other) {
        return other != bound && reads(other, *c);
      });
      if (scans && !changes(condition, *c))
        return c;
    }
  }
  return std::nullopt;
}

/// `memcmp(p, "..", 9)`.
bool comparesBytes(const ir::Node& n, const Cursor& c) {
  const ir::Node* call = bare(&n);
  while (call && call->kind != K::Call && !call->kids.empty())
    call = bare(call->kids.front());
  if (!call || call->kind != K::Call || call->kids.size() != 4)
    return false;
  const ir::Node* callee = bare(call->kids[0]);
  const ir::Node* size = bare(call->kids[3]);
  return callee && callee->name.find("cmp") != std::string::npos && size &&
         (size->intValue || size->kind == K::SizeOf) &&
         (variableOf(call->kids[1]) == c.pointer || variableOf(call->kids[2]) == c.pointer);
}

/// The read of `part` that goes on past the end: one that does not stop at a
/// terminator.
const ir::Node* overrun(const ir::Node& part, const Cursor& c) {
  if (comparesBytes(part, c))
    return &part;
  const ir::Node* n = bare(&part);
  if (!n || n->kind != K::Binary || n->kids.size() != 2 ||
      (n->opSpelling != "!=" && n->opSpelling != "=="))
    return nullptr;
  for (int side = 0; side < 2; ++side) {
    const ir::Node* value = bare(n->kids[1 - side]);
    const ir::Node* at = bare(n->kids[side]);
    if (!at || !value || !value->intValue)
      continue;
    const auto e = elementOf(*at);
    if (!e || e->first.pointer != c.pointer || e->first.index >= 0 || e->second != 0)
      continue;
    // `!= x` goes on past a terminator, `== x` stops there unless `x` is it.
    if ((n->opSpelling == "!=") == (*value->intValue != 0))
      return at;
  }
  return nullptr;
}

enum class Seen { Nothing, Read, Stop };

/// What `n` does first with the cursor of a finished loop: reads there, or
/// something after which nothing is certain (a test, another use).
Seen firstUse(const ir::Node* n, const Cursor& c, const ir::Node*& read) {
  if (!n || n->kind == K::SizeOf || n->isUnevaluated)
    return Seen::Nothing;
  if (const auto e = elementOf(*n); e && e->first.pointer == c.pointer) {
    if (e->first.index != c.index || e->second != 0)
      return Seen::Nothing;
    read = n;
    return Seen::Read;
  }
  if (n->kind == K::DeclRef && (n->declId == c.pointer || n->declId == c.index))
    return Seen::Stop;
  if (n->kind == K::Unary && n->opSpelling == "&" && mentions(n, c.pointer))
    return Seen::Stop;
  // A store there is not this mistake; what is stored comes first.
  if (n->kind == K::Binary && n->opSpelling == "=" && n->kids.size() == 2) {
    const Seen first = firstUse(n->kids[1], c, read);
    if (first != Seen::Nothing)
      return first;
    const ir::Node* to = bare(n->kids[0]);
    if (to && (mentions(to, c.pointer) || (c.index >= 0 && mentions(to, c.index))))
      return Seen::Stop;
  }
  for (const ir::Node* k : n->kids) {
    const Seen seen = firstUse(k, c, read);
    if (seen != Seen::Nothing)
      return seen;
  }
  return Seen::Nothing;
}

const ir::Node* conditionOf(const ir::Node& loop) {
  const size_t n = loop.kids.size();
  if (loop.kind == K::While)
    return n >= 2 ? loop.kids[n - 2] : nullptr;
  if (loop.kind != K::For || n < 2)
    return nullptr;
  const std::string& roles = loop.stringValue;
  if (roles.size() == n - 1) {
    const size_t at = roles.find('c');
    return at == std::string::npos ? nullptr : loop.kids[at];
  }
  return n == 4 ? loop.kids[1] : nullptr;
}

/// `*p != x && p < end`: the byte is read, and only then is it asked whether
/// there is one. A test for the terminator may run up to the end of a string,
/// so it is no such mistake.
void boundsAfterReads(const ir::Node& n, std::vector<ShortCheck>& out) {
  if (n.kind == K::Binary && n.opSpelling == "&&") {
    std::vector<const ir::Node*> parts;
    conjuncts(&n, parts);
    for (size_t i = 1; i < parts.size(); ++i) {
      const ir::Node* bound = parts[i];
      if (bound->kind != K::Binary || bound->kids.size() != 2)
        continue;
      const std::string& op = bound->opSpelling;
      if (op != "<" && op != "<=" && op != ">" && op != ">=")
        continue;
      const int side = op[0] == '<' ? 0 : 1;
      // `p < end`, `p < end - 9`.
      const ir::Node* position = bare(bound->kids[side]);
      const ir::Node* end = bare(bound->kids[1 - side]);
      if (end && end->kind == K::Binary && end->opSpelling == "-" && end->kids.size() == 2 &&
          bare(end->kids[1]) && bare(end->kids[1])->intValue)
        end = bare(end->kids[0]);
      const auto c = cursorOf(position);
      if (!c || c->index >= 0 || !isEndOfBuffer(end, op.size() == 1))
        continue;
      bool bounded = false;
      const ir::Node* read = nullptr;
      for (size_t j = 0; j < i && !bounded; ++j) {
        bounded =
            mentions(parts[j], c->pointer) && !reads(parts[j], *c) && !comparesBytes(*parts[j], *c);
        const ir::Node* at = overrun(*parts[j], *c);
        if (at && !read)
          read = at;
      }
      if (!read || bounded)
        continue;
      ShortCheck found;
      found.why = ShortCheck::Why::BeforeBound;
      found.read = read->loc;
      found.check = bound->loc;
      found.pointer = position->name;
      out.push_back(std::move(found));
      break;
    }
    for (const ir::Node* part : parts)
      boundsAfterReads(*part, out);
    return;
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      boundsAfterReads(*k, out);
  }
}

void readsAfterLoops(const ir::Node& n, std::vector<ShortCheck>& out) {
  if (n.kind == K::Compound) {
    for (size_t i = 0; i < n.kids.size(); ++i) {
      const ir::Node* loop = n.kids[i];
      if (!loop || (loop->kind != K::While && loop->kind != K::For))
        continue;
      int count = -1;
      auto c = boundedScan(conditionOf(*loop));
      if (!c)
        c = countedScan(*loop, conditionOf(*loop), count);
      if (!c)
        c = indexedScan(*loop, conditionOf(*loop), count);
      if (!c)
        continue;
      for (size_t j = i + 1; j < n.kids.size() && j <= i + 4; ++j) {
        const ir::Node* s = n.kids[j];
        if (!s || s->kind == K::While || s->kind == K::For || s->kind == K::DoWhile ||
            s->kind == K::Compound || s->kind == K::Label || s->kind == K::Goto ||
            s->kind == K::Break || s->kind == K::Continue || s->kind == K::Case ||
            s->kind == K::Default)
          break;
        const bool branches = s->kind == K::If || s->kind == K::Switch;
        const ir::Node* looked = s;
        if (branches) {
          // Only what is certain to be evaluated: the condition.
          looked = nullptr;
          for (const ir::Node* k : s->kids) {
            if (k && k->kind != K::DeclStmt && k->kind != K::Var) {
              looked = k;
              break;
            }
          }
        }
        const ir::Node* read = nullptr;
        // A look at the count says that the end was thought of.
        if (count >= 0 && (mentions(looked, count) || (c->index >= 0 && mentions(s, count))))
          break;
        const Seen seen = firstUse(looked, *c, read);
        if (seen == Seen::Read) {
          ShortCheck found;
          found.why = ShortCheck::Why::AfterLoop;
          found.read = read->loc;
          found.check = conditionOf(*loop)->loc;
          found.pointer = bare(read->kids.front())->name;
          out.push_back(std::move(found));
        }
        if (seen != Seen::Nothing || branches || s->kind == K::Return)
          break;
      }
    }
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      readsAfterLoops(*k, out);
  }
}

// --- scans that only the content stops ---------------------------------------
// `while (!*p) p++;` or `*p && isprint(*p)` over bytes whose end the function
// knows: nothing keeps the cursor inside.

enum class Goes {
  No,     ///< not a scan of this kind
  ToByte, ///< until a certain byte comes
  ToZero, ///< until the terminator at the latest
};

bool isBytes(const ir::Node* n) {
  return isPointer(n) && n->type->pointee &&
         (n->type->pointee->canonicalKind == ir::Type::Kind::UChar ||
          n->type->pointee->canonicalKind == ir::Type::Kind::SChar ||
          n->type->pointee->canonicalKind == ir::Type::Kind::Char);
}

/// `*p`, `p[0]`: the byte at the cursor.
int byteAt(const ir::Node* n) {
  n = bare(n);
  if (!n)
    return -1;
  const ir::Node* of = nullptr;
  if (n->kind == K::Unary && n->opSpelling == "*" && !n->kids.empty()) {
    of = bare(n->kids[0]);
  } else if (n->kind == K::ArraySubscript && n->kids.size() == 2) {
    const ir::Node* k = bare(n->kids[1]);
    if (k && k->kind == K::IntegerLiteral && k->intValue == 0)
      of = bare(n->kids[0]);
  }
  return of && of->kind == K::DeclRef && isBytes(of) ? of->declId : -1;
}

/// What a part of a loop condition lets the cursor pass.
Goes passes(const ir::Node* part, int& pointer) {
  part = bare(part);
  if (!part)
    return Goes::No;
  if (const int p = byteAt(part); p >= 0) {
    pointer = p;
    return Goes::ToZero;
  }
  if (part->kind == K::Unary && part->opSpelling == "!" && !part->kids.empty()) {
    const int p = byteAt(part->kids[0]);
    if (p < 0)
      return Goes::No;
    pointer = p;
    return Goes::ToByte;
  }
  if (part->kind != K::Binary || part->kids.size() != 2 ||
      (part->opSpelling != "!=" && part->opSpelling != "=="))
    return Goes::No;
  for (int side = 0; side < 2; ++side) {
    const int p = byteAt(part->kids[side]);
    const ir::Node* value = bare(part->kids[1 - side]);
    if (p < 0 || !value || !value->intValue)
      continue;
    pointer = p;
    const bool zero = *value->intValue == 0;
    if (part->opSpelling == "!=")
      return zero ? Goes::ToZero : Goes::ToByte;
    return zero ? Goes::ToByte : Goes::No;
  }
  return Goes::No;
}

/// Whether some comparison under `n` involves the variable.
bool comparesWith(const ir::Node* n, int declId, bool pointerOnly) {
  if (!n)
    return false;
  if (n->kind == K::Binary && n->kids.size() == 2 &&
      (n->opSpelling == "<" || n->opSpelling == "<=" || n->opSpelling == ">" ||
       n->opSpelling == ">=" || n->opSpelling == "==" || n->opSpelling == "!=")) {
    for (int side = 0; side < 2; ++side) {
      const ir::Node* mine = bare(n->kids[side]);
      const ir::Node* other = bare(n->kids[1 - side]);
      if (!mine || !mentions(mine, declId))
        continue;
      // `*p != x` compares what is there, not where the cursor is.
      if (pointerOnly ? isPointer(mine) && isPointer(other) : !isPointer(mine))
        return true;
    }
  }
  return std::any_of(n->kids.begin(), n->kids.end(),
                     [&](const ir::Node* k) { return comparesWith(k, declId, pointerOnly); });
}

/// The variables the cursor is set from: `cp = buf + off`.
void sources(const ir::Node& n, int pointer, std::set<int>& out) {
  const ir::Node* value = nullptr;
  if (n.kind == K::Var && n.declId == pointer && !n.kids.empty())
    value = n.kids.back();
  if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2 &&
      variableOf(n.kids[0]) == pointer)
    value = n.kids[1];
  // Only the same bytes: what is read out of `s->data` is not `s`.
  while (value) {
    value = bare(value);
    if (!value)
      break;
    if (value->kind == K::DeclRef) {
      if (isPointer(value))
        out.insert(value->declId);
    } else if (value->kind == K::Binary && value->kids.size() == 2 &&
               (value->opSpelling == "+" || value->opSpelling == "-")) {
      value = value->kids[isPointer(bare(value->kids[0])) ? 0 : 1];
      continue;
    } else if (value->kind == K::Unary && value->opSpelling == "&" && !value->kids.empty()) {
      const ir::Node* of = bare(value->kids[0]);
      if (of && of->kind == K::ArraySubscript && of->kids.size() == 2) {
        value = of->kids[0];
        continue;
      }
    }
    break;
  }
  for (const ir::Node* k : n.kids)
    if (k)
      sources(*k, pointer, out);
}

/// The loop is left from inside: what leaves it may be the bound.
bool leavesInside(const ir::Node* n) {
  if (!n)
    return false;
  if (n->kind == K::Break || n->kind == K::Return || n->kind == K::Goto)
    return true;
  return std::any_of(n->kids.begin(), n->kids.end(), leavesInside);
}

void unboundedScans(const ir::Node& function, const ir::Node& n, std::vector<ShortCheck>& out) {
  if (n.kind == K::While || n.kind == K::For) {
    const ir::Node* condition = conditionOf(n);
    std::vector<const ir::Node*> parts;
    conjuncts(condition, parts);
    int pointer = -1;
    Goes goes = Goes::No;
    const ir::Node* first = nullptr;
    bool bounded = false;
    for (const ir::Node* part : parts) {
      int p = -1;
      const Goes g = passes(part, p);
      if (g != Goes::No) {
        // Of two tests of one byte the one that stops earlier counts.
        goes = goes == Goes::ToZero ? goes : g;
        pointer = p;
        first = first ? first : part;
      }
    }
    // Every other part must be about the byte too: a count, an end or a flag
    // may be what keeps the loop inside.
    std::set<int> variables;
    const std::function<void(const ir::Node&)> collect = [&](const ir::Node& k) {
      if ((k.kind == K::Var || k.kind == K::ParmVar) && k.declId >= 0)
        variables.insert(k.declId);
      for (const ir::Node* kid : k.kids)
        if (kid)
          collect(*kid);
    };
    if (pointer >= 0)
      collect(function);
    for (const ir::Node* part : parts)
      bounded = bounded || std::any_of(variables.begin(), variables.end(),
                                       [&](int v) { return v != pointer && mentions(part, v); });
    const bool advances = pointer >= 0 && steps(&n, pointer, "++");
    if (first && advances && !bounded && !leavesInside(&n)) {
      // What the cursor is set from, and that from: `cp = name`,
      // `name = &buf[i]`.
      std::set<int> from{pointer};
      for (int step = 0; step < 3; ++step) {
        const std::set<int> known = from;
        for (const int v : known)
          sources(function, v, from);
      }
      std::set<int> lengths;
      bool given = false; // the bytes came in as a parameter
      for (const ir::Node* k : function.kids) {
        if (!k || k->kind != K::ParmVar || k->declId < 0)
          continue;
        given = given || (from.count(k->declId) && isBytes(k));
        if (!isPointer(k) && namesByteCount(k->name))
          lengths.insert(k->declId);
      }
      // The end is known: the cursor, or what it is set from, is compared
      // with a pointer, or the length given with the buffer is tested.
      const bool counted = given && std::any_of(lengths.begin(), lengths.end(), [&](int v) {
                             return !mentions(&n, v) && comparesWith(&function, v, false);
                           });
      const bool ended = !comparesWith(&n, pointer, true) &&
                         (counted || std::any_of(from.begin(), from.end(), [&](int v) {
                            return comparesWith(&function, v, true);
                          }));
      const std::function<const ir::Node*(const ir::Node&)> use =
          [&](const ir::Node& k) -> const ir::Node* {
        if (k.kind == K::DeclRef && k.declId == pointer)
          return &k;
        for (const ir::Node* kid : k.kids)
          if (kid)
            if (const ir::Node* found = use(*kid))
              return found;
        return nullptr;
      };
      const ir::Node* read = use(*first);
      // A string stops at its terminator, and walking one is how it is meant to
      // be used. Only bytes that came in with a length need not have one, and a
      // scan for nothing but the terminator says that there is one.
      if (ended && read &&
          (goes == Goes::ToByte || (counted && parts.size() > 1 &&
                                    read->type->pointee->canonicalKind == ir::Type::Kind::UChar))) {
        ShortCheck found;
        found.why = ShortCheck::Why::UnboundedScan;
        found.read = first->loc;
        found.check = condition->loc;
        found.pointer = read->name;
        out.push_back(std::move(found));
      }
    }
  }
  for (const ir::Node* k : n.kids) {
    if (k)
      unboundedScans(function, *k, out);
  }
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
  std::vector<ShortCheck> out = Analysis(function, helpers).run();
  readsAfterLoops(function, out);
  boundsAfterReads(function, out);
  unboundedScans(function, function, out);
  return out;
}

} // namespace kagami::checkers
