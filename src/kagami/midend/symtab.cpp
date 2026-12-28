// src/kagami/midend/symtab.cpp — symbol table v0 implementation.
//
// Spec trace: 02-architecture §3.2; impl 0003 T-05.

#include "midend/symtab.h"

namespace kagami::midend {

std::string storageToString(Storage s) {
  switch (s) {
  case Storage::Param:
    return "param";
  case Storage::Local:
    break;
  }
  return "local";
}

void SymbolTable::collectVarsInKids(ir::Node& n) {
  for (ir::Node* k : n.kids) {
    if (!k)
      continue;
    switch (k->kind) {
    case ir::Node::Kind::Var:
      add(*k, Storage::Local);
      break;
    case ir::Node::Kind::Function:
      break; // nested function (lambda): not descended into in v0
    default:
      collectVars(*k);
      break;
    }
  }
}

void SymbolTable::collectVars(ir::Node& body) {
  if (body.kind == ir::Node::Kind::Var)
    add(body, Storage::Local);
  collectVarsInKids(body);
}

SymbolTable SymbolTable::build(const ir::Node& fn) {
  SymbolTable t;
  if (fn.kind != ir::Node::Kind::Function)
    return t;

  // Parameters come first (Function kids: ParmVar..., body).
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::ParmVar)
      t.add(*k, Storage::Param);
  }

  // Body: first Compound child (if any — prototypes have none).
  for (ir::Node* k : fn.kids) {
    if (k && k->kind == ir::Node::Kind::Compound) {
      t.collectVars(*k);
      break;
    }
  }
  return t;
}

void SymbolTable::add(const ir::Node& decl, Storage storage) {
  if (decl.name.empty())
    return;
  if (index_.count(decl.name))
    return; // shadowing: first declaration wins (v0)
  index_[decl.name] = syms_.size();
  Symbol s;
  s.declId = decl.declId;
  s.isImplicit = decl.isImplicit;
  s.name = decl.name;
  s.storage = storage;
  s.type = decl.type;
  s.decl = decl.loc;
  syms_.push_back(std::move(s));
}

const Symbol* SymbolTable::find(const std::string& name) const {
  auto it = index_.find(name);
  if (it == index_.end())
    return nullptr;
  return &syms_[it->second];
}

// ---------------------------------------------------------------------------
// DeclIndex (T-07)
// ---------------------------------------------------------------------------

namespace {

bool isIndexedDecl(ir::Node::Kind k) {
  switch (k) {
  case ir::Node::Kind::Function:
  case ir::Node::Kind::Var:
  case ir::Node::Kind::Record:
  case ir::Node::Kind::Enum:
  case ir::Node::Kind::EnumConstant:
  case ir::Node::Kind::Typedef:
  case ir::Node::Kind::Namespace:
  case ir::Node::Kind::LinkageSpec:
    return true;
  default:
    return false;
  }
}

bool isScopable(ir::Node::Kind k) {
  switch (k) {
  case ir::Node::Kind::Namespace:
  case ir::Node::Kind::LinkageSpec:
  case ir::Node::Kind::Enum: // constants leak into the enclosing scope (C)
    return true;
  default:
    return false;
  }
}

} // namespace

DeclIndex DeclIndex::build(const ir::TranslationUnit& tu) {
  DeclIndex idx;
  if (tu.root)
    idx.indexScope(*tu.root);
  return idx;
}

void DeclIndex::indexScope(ir::Node& n) {
  for (ir::Node* k : n.kids) {
    if (!k)
      continue;
    if (isIndexedDecl(k->kind))
      addDecl(*k);
    if (isScopable(k->kind))
      indexScope(*k);
  }
}

void DeclIndex::addDecl(ir::Node& n) {
  if (n.name.empty())
    return;
  if (index_.count(n.name))
    return; // first declaration wins
  index_[n.name] = &n;
}

const ir::Node* DeclIndex::find(std::string_view name) const {
  auto it = index_.find(std::string(name));
  if (it == index_.end())
    return nullptr;
  return it->second;
}

std::vector<const ir::Node*> DeclIndex::fields(const ir::Node* record) const {
  std::vector<const ir::Node*> out;
  if (!record || record->kind != ir::Node::Kind::Record)
    return out;
  for (ir::Node* k : record->kids) {
    if (k && k->kind == ir::Node::Kind::Field)
      out.push_back(k);
  }
  return out;
}

const ir::Node* DeclIndex::findField(const ir::Node* record, std::string_view name) const {
  if (!record || record->kind != ir::Node::Kind::Record)
    return nullptr;
  for (ir::Node* k : record->kids) {
    if (k && k->kind == ir::Node::Kind::Field && k->name == name)
      return k;
  }
  return nullptr;
}

} // namespace kagami::midend
