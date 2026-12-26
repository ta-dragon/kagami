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

} // namespace kagami::midend
