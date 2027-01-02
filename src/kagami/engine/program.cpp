// src/kagami/engine/program.cpp

#include "engine/program.h"

#include "engine/engine_impl.h"
#include "engine/link.h"
#include "engine/pack.h"

namespace kagami::engine {

using K = ir::Node::Kind;

bool hasBody(const ir::Node& fn) {
  return std::any_of(fn.kids.begin(), fn.kids.end(),
                     [](const ir::Node* k) { return k && k->kind == K::Compound; });
}

bool followable(const ir::Node& fn, const std::set<const ir::Node*>& incomplete) {
  return fn.declId >= 0 && !incomplete.count(&fn) && hasBody(fn) &&
         !(fn.type && isReferenceType(fn.type->returnType));
}

namespace {

/// Every node that runs or declares something, lambda and local class bodies
/// included. `fn` is the function it is in (null: at namespace scope).
template <class Visit>
void walk(const ir::Node& n, const ir::Node* parent, const ir::Node* fn, const Visit& visit) {
  visit(n, parent, fn);
  const ir::Node* inside = n.kind == K::Function ? &n : fn;
  for (const ir::Node* k : n.kids) {
    if (k)
      walk(*k, &n, inside, visit);
  }
  for (const ir::Node* k : n.localMethods)
    walk(*k, &n, inside, visit);
  if (n.lambdaFn)
    walk(*n.lambdaFn, &n, inside, visit);
  for (const ir::Node* k : n.refCaptures)
    visit(*k, nullptr, inside); // bound by reference
}

/// A variable that holds one scalar value.
bool isScalar(const ir::Type* t) {
  return t && !isReferenceType(t) && (isPointerType(t) || midend::intTypeOf(t));
}

bool isConstObject(const ir::Type* t) {
  const std::string& s = t->spelling;
  if (s.find("volatile") != std::string::npos)
    return false;
  if (t->isPointer)
    return s.find("*const") != std::string::npos;
  return s.rfind("const ", 0) == 0 || s.find(" const") != std::string::npos;
}

/// An initializer whose value does not depend on when it runs.
bool isConstantExpression(const ir::Node* n, ir::Arena& arena) {
  if (!n)
    return false;
  switch (n->kind) {
  case K::IntegerLiteral:
  case K::CharacterLiteral:
  case K::BoolLiteral:
  case K::NullLiteral:
  case K::StringLiteral:
  case K::SizeOf:
    return true;
  case K::DeclRef: { // enum constants and functions
    if (n->type && n->type->canonicalKind == ir::Type::Kind::Function)
      return true;
    const ir::Node* d = n->refId >= 0 ? arena.node(n->refId) : nullptr;
    return d && d->kind == K::EnumConstant;
  }
  case K::ParenExpr:
  case K::Unexposed:
    return n->kids.size() == 1 && isConstantExpression(n->kids.front(), arena);
  case K::Cast:
    return !n->kids.empty() && isConstantExpression(n->kids.back(), arena);
  case K::Unary:
    return (n->opSpelling == "-" || n->opSpelling == "~" || n->opSpelling == "!" ||
            n->opSpelling == "+" || n->opSpelling == "&") &&
           n->kids.size() == 1 && isConstantExpression(n->kids.front(), arena);
  case K::Binary:
    return !isAssignOp(n->opSpelling) && n->opSpelling != "," && n->kids.size() == 2 &&
           isConstantExpression(n->kids[0], arena) && isConstantExpression(n->kids[1], arena);
  default:
    return false;
  }
}

} // namespace

bool initializerKnown(const ir::TranslationUnit& tu, const ir::Node& var) {
  return !var.kids.empty() && tu.arena && isConstantExpression(var.kids.back(), *tu.arena);
}

Program::Program(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions,
                 const std::set<const ir::Node*>& incomplete, const LinkIndex* link, size_t unit)
    : tu_(tu), link_(link), unit_(unit), nextDecl_(tu.declCount), wrappers_(&tu) {
  for (const ir::Node* fn : functions) {
    if (fn && followable(*fn, incomplete))
      bodies_.emplace(fn->declId, fn);
  }
  scanGlobals(tu, functions);
  if (!link_)
    return;
  for (const auto& [decl, symbol] : tu.symbols) {
    if (!symbol.external)
      continue;
    externalIds_.emplace(symbol.name, decl);
    wanted_.emplace(decl, Wanted{true, 0, symbol.name, symbol.signature});
  }
  for (const auto& [decl, name] : tu.fieldNames)
    fieldIds_.emplace(name, decl);
}

const ir::Node* Program::body(int declId) {
  const auto it = bodies_.find(declId);
  if (it != bodies_.end())
    return it->second;
  return import(declId, true);
}

ir::Node* Program::import(int declId, bool function) {
  if (!link_ || !tu_.arena)
    return nullptr;
  const auto [slot, fresh] = built_.emplace(declId, nullptr);
  if (!fresh)
    return slot->second;
  const auto wanted = wanted_.find(declId);
  if (wanted == wanted_.end())
    return nullptr;
  const Wanted& w = wanted->second;
  const auto found =
      w.external ? link_->external(w.name, w.signature) : link_->internal(w.unit, w.name);
  if (!found || found->item->function != function)
    return nullptr;
  const size_t from = found->unit;
  std::map<std::string, int> locals; // nothing: each use of this code its own
  ir::Node* node = unpackNode(found->item->code, *tu_.arena, [&](const PackedDecl& d) {
    switch (d.kind) {
    case PackedDecl::Kind::External: {
      const auto [id, added] = externalIds_.emplace(d.name, nextDecl_);
      if (added)
        ++nextDecl_;
      wanted_.emplace(id->second, Wanted{true, 0, d.name, d.signature});
      return id->second;
    }
    case PackedDecl::Kind::Internal: {
      const auto [id, added] = internalIds_.emplace(std::make_pair(from, d.name), nextDecl_);
      if (added)
        ++nextDecl_;
      wanted_.emplace(id->second, Wanted{false, from, d.name, {}});
      return id->second;
    }
    case PackedDecl::Kind::Field: {
      const auto [id, added] = fieldIds_.emplace(d.name, nextDecl_);
      if (added)
        ++nextDecl_;
      return id->second;
    }
    case PackedDecl::Kind::Local:
      break;
    }
    return nextDecl_++;
  });
  built_[declId] = node;
  if (function)
    imported_.push_back(node);
  return node;
}

const midend::Cfg* Program::cfg(const ir::Node& fn) {
  std::unique_ptr<midend::Cfg>& slot = cfgs_[&fn];
  if (!slot)
    slot = midend::buildCfg(const_cast<ir::Node*>(&fn));
  return slot.get();
}

const ir::Node* Program::constantGlobal(int declId) {
  const auto it = constants_.find(declId);
  if (it != constants_.end())
    return it->second;
  const auto wanted = wanted_.find(declId);
  if (!link_ || wanted == wanted_.end())
    return nullptr;
  const Wanted& w = wanted->second;
  const auto found =
      w.external ? link_->external(w.name, w.signature) : link_->internal(w.unit, w.name);
  if (!found || found->item->function || !found->item->known)
    return nullptr;
  // Constant by its definition, by the evidence of its own unit, or written by
  // no unit of the whole program.
  if (!found->item->fixed && !(w.external && link_->neverWritten(w.name)))
    return nullptr;
  const ir::Node* var = import(declId, false);
  if (var)
    borrowed_.insert(declId);
  return var;
}

std::string Program::recordName(const ir::Type* t) {
  if (!t)
    return {};
  // Inside its namespace a class is named without it: compare the full names.
  while (t->base)
    t = t->base;
  std::string s = t->spelling;
  for (const char* prefix : {"const ", "struct ", "class "}) {
    if (s.rfind(prefix, 0) == 0)
      s.erase(0, std::string(prefix).size());
  }
  return s;
}

const ir::Node* Program::destructorOf(const std::string& record, bool exact) {
  const auto it = destructors_.find(record);
  if (it == destructors_.end() || (it->second.isVirtual && !exact))
    return nullptr;
  return body(it->second.declId);
}

bool Program::isVirtualMethod(int declId) const {
  const auto it = declared_.find(declId);
  return it != declared_.end() && it->second.second;
}

const ir::Node* Program::overrider(const std::string& record, int declId) {
  const auto method = declared_.find(declId);
  const auto members = methods_.find(record);
  if (method == declared_.end() || members == methods_.end())
    return nullptr;
  const auto it = members->second.find(method->second.first);
  return it == members->second.end() ? nullptr : body(it->second);
}

UnitGlobals scanUnitGlobals(const ir::TranslationUnit& tu) {
  UnitGlobals out;
  if (!tu.root)
    return out;
  std::map<int, UnitGlobal>& globals = out.vars;

  walk(*tu.root, nullptr, nullptr, [&](const ir::Node& n, const ir::Node*, const ir::Node* fn) {
    if (n.kind != K::Var || n.declId < 0 || !isScalar(n.type) || (fn && !n.hasStaticStorage) ||
        n.type->spelling.find("volatile") != std::string::npos)
      return;
    UnitGlobal& g = globals[n.declId];
    g.internal = g.internal || n.isInternal;
    g.constant = g.constant || isConstObject(n.type);
    // The definition: with an initializer, else not merely `extern`.
    if (!g.var || !n.kids.empty() || (g.var->kids.empty() && !n.hasStaticStorage))
      g.var = &n;
  });

  // How each name is used. A read is wrapped in the conversion to its value.
  std::map<const ir::Node*, const ir::Node*> parents;
  walk(*tu.root, nullptr, nullptr,
       [&](const ir::Node& n, const ir::Node* parent, const ir::Node* fn) {
         parents[&n] = parent;
         if (n.kind != K::DeclRef || n.declId < 0)
           return;
         const ir::Node* use = parent;
         const ir::Node* child = &n;
         while (use && use->kind == K::ParenExpr) {
           child = use;
           use = parents[use];
         }
         if (n.type && n.type->canonicalKind == ir::Type::Kind::Function) {
           // The callee of a call, possibly through the decay to a pointer.
           if (use && use->kind == K::Unexposed) {
             child = use;
             use = parents[use];
           }
           if (!(use && use->kind == K::Call && !use->kids.empty() && use->kids.front() == child))
             out.callbacks.insert(n.declId);
           return;
         }
         const auto it = globals.find(n.declId);
         if (it == globals.end() || (use && use->kind == K::Unexposed))
           return;
         const bool assigned = use && use->kind == K::Binary && isAssignOp(use->opSpelling) &&
                               !use->kids.empty() && use->kids.front() == child;
         const bool stepped =
             use && use->kind == K::Unary && (use->opSpelling == "++" || use->opSpelling == "--");
         if (assigned || stepped) {
           it->second.written = true;
           it->second.writers.insert(fn ? fn->declId : -1);
         } else {
           it->second.taken = true;
         }
       });
  return out;
}

void Program::scanGlobals(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions) {
  if (!tu.root)
    return;
  walk(*tu.root, nullptr, nullptr, [&](const ir::Node& n, const ir::Node*, const ir::Node*) {
    if (n.kind != K::Record)
      return;
    // A system header's class is not the program's to look into.
    if (n.isSystemHeader)
      return;
    const std::string record = recordName(n.type);
    for (const ir::Node* k : n.kids) {
      if (!k || k->kind != K::Function || k->declId < 0)
        continue;
      if (k->name.rfind('~', 0) == 0) {
        destructors_.emplace(record, Destructor{k->declId, k->isVirtual});
        continue;
      }
      const std::string signature = k->name + " " + (k->type ? k->type->spelling : std::string());
      methods_[record].emplace(signature, k->declId);
      declared_.emplace(k->declId, std::make_pair(signature, k->isVirtual));
    }
  });
  UnitGlobals globals = scanUnitGlobals(tu);
  for (const ir::Node* fn : functions) {
    if (fn && fn->isVirtual)
      globals.callbacks.insert(fn->declId);
  }
  for (const auto& [decl, g] : globals.vars) {
    const ir::Node* init = g.var->kids.empty() ? nullptr : g.var->kids.back();
    const bool known = init ? initializerKnown(tu, *g.var) : g.internal && !g.constant;
    if (known && (g.constant || (g.internal && !g.written && !g.taken)))
      constants_.emplace(decl, g.var);
    if (g.internal && !g.taken && std::none_of(g.writers.begin(), g.writers.end(), [&](int w) {
          return globals.callbacks.count(w) != 0;
        }))
      private_.insert(decl);
  }
}

} // namespace kagami::engine
