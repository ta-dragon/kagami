// src/kagami/engine/program.h — what the path engine knows about a whole
// translation unit (T-88): which bodies calls run and which globals keep
// their value.

#pragma once

#include "engine/wrappers.h"
#include "ir/ir.h"
#include "midend/cfg.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kagami::engine {

class LinkIndex;

/// A variable of static storage that holds one scalar.
struct UnitGlobal {
  const ir::Node* var = nullptr; ///< the definition
  bool internal = false, constant = false, written = false, taken = false;
  std::set<int> writers; ///< declIds of the functions that assign it
};

struct UnitGlobals {
  std::map<int, UnitGlobal> vars; ///< by declId
  std::set<int> callbacks;        ///< functions used other than by calling them
};

UnitGlobals scanUnitGlobals(const ir::TranslationUnit& tu);

bool hasBody(const ir::Node& fn);

/// Calls of `fn` can be explored.
bool followable(const ir::Node& fn, const std::set<const ir::Node*>& incomplete);

/// The initializer of `var` says what it starts as.
bool initializerKnown(const ir::TranslationUnit& tu, const ir::Node& var);

class Program {
 public:
  /// `incomplete`: functions whose IR may lack statements (Context::incomplete).
  /// `link`: what the other units offer (T-89), `unit` being this one; their
  /// definitions are built into the tree of `tu` when something asks for them.
  Program(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions,
          const std::set<const ir::Node*>& incomplete, const LinkIndex* link = nullptr,
          size_t unit = 0);

  /// The definition a call of declaration `declId` runs, or null when it is
  /// unknown or must not be explored. The one place callees are resolved.
  const ir::Node* body(int declId);

  /// The functions of other units built so far, in the order asked for.
  const std::vector<ir::Node*>& imported() const { return imported_; }

  const midend::Cfg* cfg(const ir::Node& fn);

  /// A callee that ran over the limits of one call. Exploring it is not tried
  /// again for any function of the unit: what is cut short is thrown away.
  void noteCostly(const ir::Node& fn) { costly_.insert(&fn); }
  bool costly(const ir::Node& fn) const { return costly_.count(&fn) != 0; }

  /// The variable of a global whose value never changes: constants, and
  /// statics that nothing writes. Its initializer (none: zero) is its value.
  const ir::Node* constantGlobal(int declId);
  /// That answer rests on other units: the function on its own does not have it.
  bool borrowed(int declId) const { return borrowed_.count(declId) != 0; }

  /// A static that code outside this translation unit cannot write.
  bool privateGlobal(int declId) const { return private_.count(declId) != 0; }

  /// The destructor of the record `type`, if it has one that can be followed.
  /// A virtual one only when `type` is what the object is (`exact`).
  const ir::Node* destructorOf(const ir::Type* type, bool exact = false) {
    return destructorOf(recordName(type), exact);
  }
  const ir::Node* destructorOf(const std::string& record, bool exact);
  /// The body a call of the virtual method `declId` runs on an object of class
  /// `record`; null when the class does not declare it itself (T-100).
  const ir::Node* overrider(const std::string& record, int declId);
  bool isVirtualMethod(int declId) const;
  /// The full name of a class, however a type spells it.
  static std::string recordName(const ir::Type* type);

  /// What the bodies say about wrappers (T-95).
  WrapperFacts& wrappers() { return wrappers_; }

 private:
  /// A declaration that another unit's definition may stand behind.
  struct Wanted {
    bool external = true;
    size_t unit = 0; ///< internal: whose
    std::string name, signature;
  };

  void scanGlobals(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions);
  /// The definition of `declId` built from the index, or null.
  ir::Node* import(int declId, bool function);

  std::map<int, const ir::Node*> bodies_;
  std::set<const ir::Node*> costly_;
  std::map<const ir::Node*, std::unique_ptr<midend::Cfg>> cfgs_;
  std::map<int, const ir::Node*> constants_;
  std::set<int> private_;
  struct Destructor {
    int declId = -1;
    bool isVirtual = false;
  };
  std::map<std::string, Destructor> destructors_;             ///< by record
  std::map<std::string, std::map<std::string, int>> methods_; ///< record → signature
  std::map<int, std::pair<std::string, bool>> declared_;      ///< method → signature, virtual

  const ir::TranslationUnit& tu_;
  const LinkIndex* link_ = nullptr;
  size_t unit_ = 0;
  int nextDecl_ = 0;
  WrapperFacts wrappers_;
  std::map<int, Wanted> wanted_;           ///< declId → what to look up
  std::map<std::string, int> externalIds_; ///< linkage name → declId
  std::map<std::string, int> fieldIds_;    ///< "record.field" → declId
  std::map<std::pair<size_t, std::string>, int> internalIds_;
  std::map<int, ir::Node*> built_; ///< asked for already; may be null
  std::vector<ir::Node*> imported_;
  std::set<int> borrowed_;
};

} // namespace kagami::engine
