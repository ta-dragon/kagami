// src/kagami/engine/link.h — what the units of one analysis offer each other
// (T-89).
//
// A first pass keeps of every unit only what another one may need: the small
// functions it defines and the globals, as packed IR (engine/pack.h), and the
// names it uses and writes. Analysing a unit then builds the few definitions
// it calls into its own tree (engine/program.h).

#pragma once

#include "ir/ir.h"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kagami::engine {

/// A function or variable of one unit.
struct LinkItem {
  bool function = true;
  bool external = false;
  std::string name;      ///< linkage name
  std::string signature; ///< canonical type
  /// A variable whose definition gives its value: a constant expression, or
  /// nothing (zero).
  bool known = false;
  /// A variable the unit's own evidence shows to keep that value.
  bool fixed = false;
  std::string code;                ///< packNode
  std::set<std::string> internals; ///< names of the unit it refers to
};

struct UnitExport {
  std::vector<LinkItem> items;
  std::set<std::string> written; ///< external variables assigned or aliased
  std::set<std::string> used;    ///< external names referred to
  std::set<std::string> members; ///< members.h: what it writes of records
  std::set<std::string> paired;  ///< members whose other writers it depends on
  bool main = false;
  bool complete = false; ///< parsed without errors
};

/// What `tu` offers. `incomplete`: functions whose IR may lack statements.
UnitExport exportUnit(const ir::TranslationUnit& tu, const std::set<const ir::Node*>& incomplete,
                      bool complete);

/// The units of one analysis. set() may be called from any thread, each unit
/// once; after seal() the index is only read.
class LinkIndex {
 public:
  /// Larger functions are not kept, nor is a unit's code beyond the limit.
  static constexpr size_t kMaxNodes = 5000;
  static constexpr size_t kMaxUnitBytes = size_t{4} << 20;
  static constexpr size_t kMaxBytes = size_t{256} << 20;

  explicit LinkIndex(size_t units) : units_(units) {}

  void set(size_t unit, UnitExport offered);
  /// Keep the units' code up to `maxBytes`, in unit order, and index it.
  void seal(size_t maxBytes = kMaxBytes);

  struct Found {
    size_t unit;
    const LinkItem* item;
  };
  /// The one definition another unit's `name` can mean: none when there is
  /// none, or several that differ and the signature does not decide.
  std::optional<Found> external(const std::string& name, const std::string& signature) const;
  std::optional<Found> internal(size_t unit, const std::string& name) const;
  /// The project is a program, all of it was read, and nothing writes `name`.
  bool neverWritten(const std::string& name) const;
  /// The project is a program and all of it was read.
  bool closed() const { return closed_; }
  /// A unit other than `unit` writes this member or record (memberWrites).
  bool writtenByOthers(const std::string& key, size_t unit) const;
  /// The other units whose content the analysis of `unit` may depend on.
  std::vector<size_t> dependencies(size_t unit) const;

 private:
  /// The code of an item with everything of its unit that it refers to.
  std::string closure(const Found& found) const;

  std::vector<UnitExport> units_;
  std::map<std::string, std::vector<Found>> external_;
  std::vector<std::map<std::string, const LinkItem*>> internal_;
  std::map<std::string, std::set<size_t>> writers_;
  std::map<std::string, std::set<size_t>> memberWriters_;
  bool closed_ = false;
};

} // namespace kagami::engine
