// src/kagami/engine/state.h — values, memory regions and the per-path state.
//
// Variables are keyed by declaration id and objects by region id, never by
// name. Unknown values are symbols with identity: what one path learns about
// a symbol (range, null or not) holds for every copy of it on that path.

#pragma once

#include "engine/models.h"
#include "ir/ir.h"
#include "midend/int_type.h"
#include "midend/range.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace kagami::engine {

using RegionId = std::uint32_t; ///< 0: unknown memory
using SymId = std::uint32_t;

/// Sorted-vector map: cheap to copy when a path forks.
template <class K, class V> class FlatMap {
 public:
  using Item = std::pair<K, V>;
  const V* find(const K& k) const {
    const auto it = lower(k);
    return it != items_.end() && it->first == k ? &it->second : nullptr;
  }
  V* find(const K& k) {
    const auto it = lower(k);
    return it != items_.end() && it->first == k ? &items_[it - items_.begin()].second : nullptr;
  }
  V& operator[](const K& k) {
    const auto it = lower(k);
    const size_t at = it - items_.begin();
    if (it == items_.end() || !(it->first == k))
      items_.insert(items_.begin() + at, Item{k, V{}});
    return items_[at].second;
  }
  void erase(const K& k) {
    const auto it = lower(k);
    if (it != items_.end() && it->first == k)
      items_.erase(items_.begin() + (it - items_.begin()));
  }
  template <class Pred> void eraseIf(Pred pred) { std::erase_if(items_, pred); }
  auto begin() const { return items_.begin(); }
  auto end() const { return items_.end(); }
  size_t size() const { return items_.size(); }
  bool empty() const { return items_.empty(); }
  void clear() { items_.clear(); }

 private:
  auto lower(const K& k) const {
    return std::lower_bound(items_.begin(), items_.end(), k,
                            [](const Item& a, const K& b) { return a.first < b; });
  }
  std::vector<Item> items_;
};

template <class T> bool contains(const std::vector<T>& v, const T& x) {
  return std::find(v.begin(), v.end(), x) != v.end();
}
template <class T> void insertSorted(std::vector<T>& v, const T& x) {
  const auto it = std::lower_bound(v.begin(), v.end(), x);
  if (it == v.end() || *it != x)
    v.insert(it, x);
}
template <class T> void eraseValue(std::vector<T>& v, const T& x) { std::erase(v, x); }

// ---------------------------------------------------------------------------
// Values
// ---------------------------------------------------------------------------

struct Value {
  enum class Kind : std::uint8_t {
    Sym,       ///< unknown, identified by `id`
    Int,       ///< integer constant: `bits` of `type`
    Null,      ///< null pointer
    Addr,      ///< address of region `id` (never null)
    Uninit,    ///< never written
    Aggregate, ///< record value copied from region `id`
  };
  /// The pointer value is null because of an assignment that replaced a
  /// pointer known to be valid (DEREF_AFTER_NULL).
  static constexpr std::uint8_t kAfterValid = 1;

  Kind kind = Kind::Sym;
  std::uint8_t flags = 0;
  std::uint32_t id = 0;
  long long bits = 0;
  midend::IntType type;

  static Value sym(SymId s) {
    Value v;
    v.id = s;
    return v;
  }
  static Value integer(long long bits, midend::IntType t) {
    Value v;
    v.kind = Kind::Int;
    v.bits = bits;
    v.type = t;
    return v;
  }
  static Value null() {
    Value v;
    v.kind = Kind::Null;
    return v;
  }
  static Value address(RegionId r) {
    Value v;
    v.kind = Kind::Addr;
    v.id = r;
    return v;
  }
  static Value uninit() {
    Value v;
    v.kind = Kind::Uninit;
    return v;
  }
  bool isSym() const { return kind == Kind::Sym; }
};

/// Immutable facts about a symbol, the same on every path.
struct SymInfo {
  std::string op;          ///< operator / callee / source name
  std::vector<Value> args; ///< operands of an interned expression
  std::optional<midend::IntType> type;
  bool pointer = false;
  /// A pure operation: the same operands give this symbol again.
  bool interned = false;
  RegionId region = 0; ///< object pointed to (0: not created yet)
  /// Result of a call or allocation: the node, and the symbol itself; pointer
  /// arithmetic on it keeps the symbol here.
  const ir::Node* source = nullptr;
  SymId origin = 0;
  bool mayBeNull = false; ///< that call may return null
  bool stored = false;    ///< a null a callee put into the caller's memory
};

// ---------------------------------------------------------------------------
// Regions
// ---------------------------------------------------------------------------

enum class RegionKind : std::uint8_t {
  Unknown,
  Local, ///< automatic variable or by-value parameter (key: declId)
  Global,
  This,
  Pointee, ///< what symbol `key` points to
  Heap,    ///< allocation site `key`, instance `index`
  Field,   ///< member `key` of `parent`
  Element, ///< element `index` of `parent`
  Literal, ///< string literal or function
};

struct Region {
  RegionKind kind = RegionKind::Unknown;
  RegionId parent = 0;
  RegionId root = 0;
  int key = 0;
  long long index = 0; ///< Element: constant index, -1 when unknown
  bool weak = false;   ///< stands for several objects: never holds a value
};

/// Size of an array object and of its elements, in bytes.
struct Extent {
  long long bytes = 0, element = 0;
};

/// Interned regions and symbols of one function run, shared by all paths.
class Universe {
 public:
  Universe();

  RegionId region(RegionKind kind, RegionId parent, int key, long long index = 0);
  const Region& get(RegionId r) const { return regions_[r]; }
  RegionId rootOf(RegionId r) const { return regions_[r].root; }
  RegionKind rootKind(RegionId r) const { return regions_[regions_[r].root].kind; }
  bool within(RegionId r, RegionId ancestor) const;

  SymId newSym(SymInfo info);
  SymId symCount() const { return static_cast<SymId>(syms_.size()); } ///< the next id
  /// Same operator and operands give the same symbol.
  SymId intern(const std::string& op, const std::vector<Value>& args,
               std::optional<midend::IntType> type);
  SymInfo& sym(SymId s) { return syms_[s]; }
  const SymInfo& sym(SymId s) const { return syms_[s]; }
  RegionId pointeeOf(SymId s);
  void setExtent(RegionId r, Extent e) { extents_.emplace(r, e); }
  /// A member that does not start its record.
  void setShifted(RegionId r) { shifted_.insert(r); }
  bool shifted(RegionId r) const { return shifted_.count(r) != 0; }
  const Extent* extent(RegionId r) const {
    const auto it = extents_.find(r);
    return it == extents_.end() ? nullptr : &it->second;
  }

 private:
  std::vector<Region> regions_;
  std::map<std::tuple<int, RegionId, int, long long>, RegionId> regionIds_;
  std::vector<SymInfo> syms_;
  std::map<std::string, SymId> interned_;
  std::map<RegionId, Extent> extents_;
  std::set<RegionId> shifted_;
};

// ---------------------------------------------------------------------------
// Path state
// ---------------------------------------------------------------------------

enum class Nullness : std::uint8_t { Unknown, Null, NonNull };

/// What one path knows about a symbol.
struct Facts {
  std::optional<midend::IntRange> range;
  std::vector<long long> excluded;
  Nullness nullness = Nullness::Unknown;
  /// A side of `range` that only reflects the limit of some type (`a < n` with
  /// an unknown `n`): it prunes paths but is no evidence for a defect.
  bool openLow = false, openHigh = false;
  bool zeroAdmitted = false; ///< a check left zero possible
  bool fromDeref = false;    ///< non-null only because it was dereferenced
  /// Narrowed by a test inside a callee: prunes paths, but says nothing about
  /// the caller. `seen` is what the caller itself knew of the range.
  bool assumed = false;
  /// An external predicate was true of it (`if (is_valid(p))`).
  bool vouched = false;
  std::optional<midend::IntRange> seen;
};

struct Object {
  enum class Status : std::uint8_t { None, Allocated, Freed };
  Status status = Status::None;
  bool escaped = false; ///< reachable from code outside this function
  Family family = Family::None;
  const ir::Node* allocNode = nullptr;
  const ir::Node* freeNode = nullptr;
  /// Heap blocks of known size: `count` elements of `element` bytes.
  std::optional<std::pair<Value, Value>> size = std::nullopt;
  bool dead = false; ///< a local of a callee that returned; still referred to
};

/// realloc whose result has not been checked yet.
struct PendingRealloc {
  RegionId old = 0;
  Object before;
  /// `x = realloc(x, n)`: the assignment that dropped the old pointer.
  const ir::Node* overwrote = nullptr;
};

struct Relation {
  int op = 0; ///< 0: ==, 1: <, 2: <=
  Value a, b;
  bool truth = false;
};

/// Back edges taken to one loop head.
struct Loop {
  int count = 0;
  unsigned splits = 0; ///< State::splits at the last back edge
  bool widened = false;
};

struct State {
  FlatMap<RegionId, Value> store;
  FlatMap<SymId, Facts> facts;
  FlatMap<RegionId, Object> objects; ///< keyed by root region
  FlatMap<SymId, PendingRealloc> reallocs;
  /// Blocks whose pointer a failed `x = realloc(x, n)` overwrote with null.
  std::vector<std::pair<const ir::Node*, RegionId>> lost;
  std::vector<Relation> relations;
  std::vector<RegionId> uninit;              ///< aggregates declared without initializer
  std::vector<int> fresh;                    ///< declIds assigned and not read since
  FlatMap<const ir::Node*, int> allocations; ///< executions per site
  FlatMap<unsigned, Loop> loops;             ///< per loop head of the current function
  unsigned splits = 0;                       ///< times the path forked
  std::int32_t lastEvent = -1;

  bool escaped(RegionId root) const {
    const Object* o = objects.find(root);
    return o && o->escaped;
  }
};

} // namespace kagami::engine
