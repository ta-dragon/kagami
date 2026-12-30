// src/kagami/engine/program.h — what the path engine knows about a whole
// translation unit (T-88): which bodies calls run and which globals keep
// their value.

#pragma once

#include "ir/ir.h"
#include "midend/cfg.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace kagami::engine {

class Program {
 public:
  /// `incomplete`: functions whose IR may lack statements (Context::incomplete).
  Program(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions,
          const std::set<const ir::Node*>& incomplete);

  /// The definition a call of declaration `declId` runs, or null when it is
  /// unknown or must not be explored. The one place callees are resolved.
  const ir::Node* body(int declId) const;

  const midend::Cfg* cfg(const ir::Node& fn);

  /// A callee that ran over the limits of one call. Exploring it is not tried
  /// again for any function of the unit: what is cut short is thrown away.
  void noteCostly(const ir::Node& fn) { costly_.insert(&fn); }
  bool costly(const ir::Node& fn) const { return costly_.count(&fn) != 0; }

  /// The variable of a global whose value never changes: constants, and
  /// statics that nothing writes. Its initializer (none: zero) is its value.
  const ir::Node* constantGlobal(int declId) const;

  /// A static that code outside this translation unit cannot write.
  bool privateGlobal(int declId) const { return private_.count(declId) != 0; }

  /// Destructor of the record `type`, if this unit defines a non-virtual one.
  const ir::Node* destructorOf(const ir::Type* type) const;

 private:
  void scanGlobals(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions);

  std::map<int, const ir::Node*> bodies_;
  std::set<const ir::Node*> costly_;
  std::map<const ir::Node*, std::unique_ptr<midend::Cfg>> cfgs_;
  std::map<int, const ir::Node*> constants_;
  std::set<int> private_;
  std::map<std::string, int> destructors_; ///< record type → declId
};

} // namespace kagami::engine
