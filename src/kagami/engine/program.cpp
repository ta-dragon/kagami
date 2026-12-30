// src/kagami/engine/program.cpp

#include "engine/program.h"

#include "engine/engine_impl.h"

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

bool hasBody(const ir::Node& fn) {
  return std::any_of(fn.kids.begin(), fn.kids.end(),
                     [](const ir::Node* k) { return k && k->kind == K::Compound; });
}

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

std::string recordName(const ir::Type* t) {
  if (!t)
    return {};
  std::string s = t->spelling;
  for (const char* prefix : {"const ", "struct ", "class "}) {
    if (s.rfind(prefix, 0) == 0)
      s.erase(0, std::string(prefix).size());
  }
  return s;
}

} // namespace

Program::Program(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions,
                 const std::set<const ir::Node*>& incomplete) {
  for (const ir::Node* fn : functions) {
    if (fn && fn->declId >= 0 && !incomplete.count(fn) && hasBody(*fn) &&
        !(fn->type && isReferenceType(fn->type->returnType)))
      bodies_.emplace(fn->declId, fn);
  }
  scanGlobals(tu, functions);
}

const ir::Node* Program::body(int declId) const {
  const auto it = bodies_.find(declId);
  return it == bodies_.end() ? nullptr : it->second;
}

const midend::Cfg* Program::cfg(const ir::Node& fn) {
  std::unique_ptr<midend::Cfg>& slot = cfgs_[&fn];
  if (!slot)
    slot = midend::buildCfg(const_cast<ir::Node*>(&fn));
  return slot.get();
}

const ir::Node* Program::constantGlobal(int declId) const {
  const auto it = constants_.find(declId);
  return it == constants_.end() ? nullptr : it->second;
}

const ir::Node* Program::destructorOf(const ir::Type* type) const {
  const auto it = destructors_.find(recordName(type));
  return it == destructors_.end() ? nullptr : body(it->second);
}

void Program::scanGlobals(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& functions) {
  if (!tu.root)
    return;
  struct Global {
    const ir::Node* var = nullptr; ///< the definition
    bool internal = false, constant = false, written = false, taken = false;
    std::set<int> writers; ///< declIds of the functions that assign it
  };
  std::map<int, Global> globals;
  std::set<int> callbacks; ///< functions used other than by calling them

  walk(*tu.root, nullptr, nullptr, [&](const ir::Node& n, const ir::Node*, const ir::Node* fn) {
    if (n.kind == K::Record) {
      for (const ir::Node* k : n.kids) {
        if (k && k->kind == K::Function && !k->isVirtual && k->name.rfind('~', 0) == 0)
          destructors_.emplace(recordName(n.type), k->declId);
      }
    }
    if (n.kind != K::Var || n.declId < 0 || !isScalar(n.type) || (fn && !n.hasStaticStorage) ||
        n.type->spelling.find("volatile") != std::string::npos)
      return;
    Global& g = globals[n.declId];
    g.internal = g.internal || n.isInternal;
    g.constant = g.constant || isConstObject(n.type);
    if (!g.var || !n.kids.empty())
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
             callbacks.insert(n.declId);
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

  for (const ir::Node* fn : functions) {
    if (fn && fn->isVirtual)
      callbacks.insert(fn->declId);
  }
  for (const auto& [decl, g] : globals) {
    const ir::Node* init = g.var->kids.empty() ? nullptr : g.var->kids.back();
    const bool known =
        init ? tu.arena && isConstantExpression(init, *tu.arena) : g.internal && !g.constant;
    if (known && (g.constant || (g.internal && !g.written && !g.taken)))
      constants_.emplace(decl, g.var);
    if (g.internal && !g.taken && std::none_of(g.writers.begin(), g.writers.end(), [&](int w) {
          return callbacks.count(w) != 0;
        }))
      private_.insert(decl);
  }
}

} // namespace kagami::engine
