// src/kagami/midend/symtab.h — symbol table v0 (function scope).
//
// Spec trace: docs/spec/02-architecture.md §3.2 (symbol table),
// docs/impl/0003 T-05.
//
// v0 scope: per-function table built from the IR — ParmVar children become
// Param symbols, Var declarations inside the body become Local symbols
// (first declaration wins on shadowing; nested function bodies, e.g.
// lambdas, are not descended into). Globals/records index arrives with
// T-07.

#pragma once

#include "ir/ir.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace kagami::midend {

/// Storage class of a symbol (v0: function scope only).
enum class Storage { Param, Local };

std::string storageToString(Storage s);

struct Symbol {
  std::string name;
  Storage storage = Storage::Local;
  const ir::Type* type = nullptr; ///< IR type (never owned)
  ir::SourceLocation decl;        ///< declaration site
};

/// Per-function symbol table. Deterministic: declaration order
/// (params first, then locals in body traversal order).
class SymbolTable {
 public:
  /// Build from a Function IR node. Non-Function input → empty table.
  static SymbolTable build(const ir::Node& fn);

  /// Exact-name lookup; nullptr when absent.
  const Symbol* find(const std::string& name) const;

  const std::vector<Symbol>& symbols() const { return syms_; }

 private:
  void add(const ir::Node& decl, Storage storage);
  void collectVars(ir::Node& body);
  void collectVarsInKids(ir::Node& n);

  std::vector<Symbol> syms_;
  std::unordered_map<std::string, size_t> index_;
};

} // namespace kagami::midend
