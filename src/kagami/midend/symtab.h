// src/kagami/midend/symtab.h — symbol table v0 (function scope) +
// TU-level declaration index.
//
// Spec trace: docs/spec/02-architecture.md §3.2 (symbol table),
// docs/impl/0003 T-05/T-07.
//
// v0 scope: per-function table built from the IR — ParmVar children become
// Param symbols, Var declarations inside the body become Local symbols
// (first declaration wins on shadowing; nested function bodies, e.g.
// lambdas, are not descended into). DeclIndex (T-07) adds the TU-level
// name → decl mapping (globals/records/enums/typedefs, namespaces
// recursed) plus record field access.

#pragma once

#include "ir/ir.h"

#include <string>
#include <string_view>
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
  int declId = -1;                ///< ir::Node::declId (distinct when shadowed)
  bool isImplicit = false;        ///< range-for / catch variable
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

/// TU-level declaration index (T-07, extends the symbol table to
/// globals/records): name → decl node. Namespaces and linkage specs are
/// recursed; enum constants are included (C semantics: they leak into the
/// enclosing scope). Record fields are NOT hoisted — use fields() /
/// findField() instead. Deterministic: first declaration wins.
class DeclIndex {
 public:
  static DeclIndex build(const ir::TranslationUnit& tu);

  /// Exact-name lookup over indexed decls; nullptr when absent.
  const ir::Node* find(std::string_view name) const;

  size_t size() const { return index_.size(); }

  /// Field children of a record node, in declaration order.
  /// Non-record / nullptr input → empty.
  std::vector<const ir::Node*> fields(const ir::Node* record) const;

  /// Named field of a record; nullptr when absent / not a record.
  const ir::Node* findField(const ir::Node* record, std::string_view name) const;

 private:
  void addDecl(ir::Node& n);
  void indexScope(ir::Node& n);

  std::unordered_map<std::string, const ir::Node*> index_;
};

} // namespace kagami::midend
