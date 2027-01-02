// src/kagami/checkers/unused_variable.cpp — KGM-STY-001 implementation.

#include "checkers/unused_variable.h"

#include "midend/defuse.h"
#include "midend/symtab.h"

#include <algorithm>
#include <unordered_set>

namespace kagami::checkers {

namespace {

/// An object declared for what its constructor and destructor do (a lock
/// guard, a scope timer): declaring it is the use. A standard string or
/// container only holds a value, and an unread one is unused.
bool actsByExisting(const ir::Type* type) {
  if (!type || type->canonicalKind != ir::Type::Kind::Record || type->isPod)
    return false;
  while (type->base)
    type = type->base;
  std::string name = type->spelling.substr(0, type->spelling.find('<'));
  if (name.rfind("const ", 0) == 0)
    name.erase(0, 6);
  if (name.rfind("std::", 0) != 0)
    return true;
  name.erase(0, name.rfind("::") + 2);
  static const std::unordered_set<std::string> values = {
      "basic_string", "vector", "list",     "forward_list",  "deque",  "map",
      "multimap",     "set",    "multiset", "unordered_map", "bitset", "unordered_set",
      "pair",         "tuple",  "optional", "complex",       "array"};
  return values.count(name) == 0;
}

} // namespace

UnusedVariableChecker::UnusedVariableChecker() {
  meta_.id = "KGM-STY-001";
  meta_.name = "UNUSED_VARIABLE";
  meta_.kind = analysis::CheckerKind::Defect;
  meta_.category = "style";
  meta_.engine = analysis::EngineKind::Lint;
  meta_.integrity = 1;
  meta_.impact = analysis::Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<analysis::Defect>
UnusedVariableChecker::analyzeFunction(const ir::Node& fn, analysis::AnalysisBudget& /*budget*/) {
  if (fn.kind != ir::Node::Kind::Function)
    return {};

  auto table = midend::SymbolTable::build(fn);
  const auto points = midend::buildDefUse(fn);
  // Keyed by declaration identity, so a shadowed name does not hide a use.
  std::unordered_set<int> used;
  std::unordered_set<int> assigned;
  for (const midend::DefUsePoint& point : points) {
    if (point.kind == midend::DefUseKind::Use && point.declId >= 0)
      used.insert(point.declId);
    else if (point.declId >= 0 && point.node && point.node->kind != ir::Node::Kind::Var)
      assigned.insert(point.declId);
  }

  std::vector<analysis::Defect> defects;
  for (const midend::Symbol& symbol : table.symbols()) {
    if (symbol.storage != midend::Storage::Local || used.count(symbol.declId) != 0 ||
        symbol.isImplicit || !symbol.decl.valid() || actsByExisting(symbol.type))
      continue;
    // Writing through a reference changes what it is bound to.
    if (symbol.type && symbol.type->canonicalKind == ir::Type::Kind::Pointer &&
        !symbol.type->isPointer && assigned.count(symbol.declId) != 0)
      continue;

    analysis::Defect defect;
    defect.checker.id = "KGM-STY-001";
    defect.checker.name = "UNUSED_VARIABLE";
    defect.taxonomy.cwe = {563};
    defect.integrity = 1;
    defect.impact = analysis::Impact::Low;
    defect.location.file = symbol.decl.file;
    defect.location.line = static_cast<int>(symbol.decl.line);
    defect.location.column = static_cast<int>(symbol.decl.col);
    defect.function = fn.name;
    defect.notes.push_back("unused local variable '" + symbol.name +
                           "' (no read in the v0 def-use chain)");
    defects.push_back(std::move(defect));
  }
  return defects;
}

} // namespace kagami::checkers
