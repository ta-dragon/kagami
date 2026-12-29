// src/kagami/checkers/api_pointer.cpp — sizeof and pointer mistakes: the size of
// a pointer for the size of what it points to (467), scaling done twice (468),
// pointers into different objects (469), fixed addresses (587), casts to a type
// the object is not (588, 843), layout assumptions (188) and returned addresses
// of locals (562).

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

#include <map>

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

bool inFunction(const FunctionFacts& f, const Node* decl) { return f.parents.count(decl) != 0; }

// --- sizeof ----------------------------------------------------------------

struct SizeArgument {
  const char* name;
  size_t size;              ///< position of the size
  std::vector<int> buffers; ///< positions of the buffers it measures
};

const std::vector<SizeArgument>& sizeArguments() {
  static const std::vector<SizeArgument> table = {
      {"memcpy", 2, {0, 1}},  {"memmove", 2, {0, 1}}, {"memcmp", 2, {0, 1}},
      {"memset", 2, {0}},     {"strncpy", 2, {0}},    {"strncat", 2, {0}},
      {"strncmp", 2, {0, 1}}, {"snprintf", 1, {0}},   {"fgets", 1, {0}},
      {"read", 2, {1}},       {"write", 2, {1}},      {"recv", 2, {1}},
      {"send", 2, {1}},       {"fread", 1, {0}},      {"fwrite", 1, {0}},
      {"wcsncpy", 2, {0}},    {"memchr", 2, {0}},     {"explicit_bzero", 1, {0}},
      {"bzero", 1, {0}},      {"malloc", 0, {}},      {"calloc", 1, {}},
      {"realloc", 1, {0}}};
  return table;
}

/// `sizeof expr` where expr is a plain pointer variable or array parameter.
const Node* sizeofPointer(const UnitFacts& unit, const Node& n) {
  if (n.kind != Kind::SizeOf || n.opSpelling != "sizeof" || n.unevaluatedKids.size() != 1)
    return nullptr;
  const Node* operand = strip(n.unevaluatedKids[0]);
  if (!operand || (operand->kind != Kind::DeclRef && operand->kind != Kind::MemberRef))
    return nullptr;
  const ir::Type* t = typeOf(operand);
  if (t && t->isPointer)
    return operand;
  if (operand->kind == Kind::DeclRef) {
    const auto it = unit.decls.find(operand->declId);
    if (it != unit.decls.end() && it->second->kind == Kind::ParmVar && isArray(it->second->type))
      return operand;
  }
  return nullptr;
}

/// Is this buffer a place that holds pointers (so their size is the right one)?
bool holdsPointers(const Node* buffer) {
  const ir::Type* t = typeOf(stripCasts(buffer));
  if (!t)
    return true;
  const ir::Type* item = t->isPointer ? pointee(t) : element(t);
  return !item || item->isPointer || isArray(item) || item->canonicalKind == ir::Type::Kind::Void;
}

void sizeofSize(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind == Kind::SizeOf && n->opSpelling == "sizeof" && n->unevaluatedKids.size() == 1) {
      const Node* inner = strip(n->unevaluatedKids[0]);
      if (inner && inner->kind == Kind::SizeOf)
        sink.report(f, *n,
                    {{467}, 4, Impact::Medium, "sizeof(sizeof ...) is the size of a size_t"});
    }
  }
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    for (const SizeArgument& s : sizeArguments()) {
      if (name != s.name)
        continue;
      const Node* size = arg(*call, s.size);
      if (!size)
        break;
      const Node* found = nullptr;
      anyOf(size, [&](const Node& k) {
        if (const Node* operand = sizeofPointer(unit, k))
          found = operand;
        return found != nullptr;
      });
      if (!found)
        break;
      bool fine = false;
      std::vector<const Node*> buffers;
      for (const int i : s.buffers)
        buffers.push_back(arg(*call, static_cast<size_t>(i)));
      if (s.buffers.empty() || name == "realloc") {
        // Allocation: the destination of the result says what is wanted.
        const Node* child = nullptr;
        const Node* up = f.context(call, &child);
        while (up && up->kind == Kind::Cast)
          up = f.context(up, &child);
        const ir::Type* t = nullptr;
        if (up && up->kind == Kind::Var)
          t = canonical(up->type);
        else if (up && up->kind == Kind::Binary && up->opSpelling == "=")
          t = typeOf(up->kids[0]);
        const ir::Type* item = t ? pointee(t) : nullptr;
        fine = !item || item->isPointer || item->canonicalKind == ir::Type::Kind::Void;
      } else {
        for (const Node* b : buffers) {
          const Node* s2 = stripCasts(b);
          // memcpy(&p, &q, sizeof p): the pointer itself is what is copied.
          fine =
              fine || (s2 && s2->kind == Kind::Unary && s2->opSpelling == "&") || holdsPointers(b);
        }
      }
      if (!fine)
        sink.report(f, *call,
                    {{467},
                     4,
                     Impact::Medium,
                     "sizeof of the pointer '" + found->name +
                         "' is used as the size of what it points to"});
      break;
    }
  }
}

// --- pointer scaling -------------------------------------------------------

void pointerScaling(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Binary || n->kids.size() != 2)
      continue;
    const std::string& op = n->opSpelling;
    if (op != "+" && op != "-" && op != "+=" && op != "-=")
      continue;
    for (const int side : {0, 1}) {
      const ir::Type* t = typeOf(n->kids[side]);
      if (!t || !(t->isPointer || isArray(t)))
        continue;
      const ir::Type* item = t->isPointer ? pointee(t) : element(t);
      if (!item || item->sizeBytes <= 1)
        continue;
      const Node* other = strip(n->kids[1 - side]);
      const ir::Type* ot = typeOf(other);
      if (!other || !ot || ot->isPointer || isArray(ot))
        continue;
      // `n * sizeof(T)` or offsetof: a byte count. A quotient is not.
      const bool bytes =
          anyOf(other,
                [](const Node& k) {
                  return (k.kind == Kind::SizeOf && k.opSpelling == "sizeof") ||
                         (k.kind == Kind::Unexposed && k.name == "OffsetOfExpr");
                }) &&
          !anyOf(other,
                 [](const Node& k) {
                   return k.kind == Kind::Binary && (k.opSpelling == "/" || k.opSpelling == "%");
                 }) &&
          !anyOf(other, [](const Node& k) { return k.kind == Kind::Call; });
      // sizeof(array) / sizeof(x) style counts were excluded by the quotient.
      if (!bytes)
        continue;
      // sizeof of an array of the pointee counts elements only when divided.
      sink.report(f, *n,
                  {{468},
                   3,
                   Impact::High,
                   "a byte count is added to a pointer to " + std::to_string(item->sizeBytes) +
                       "-byte items: the compiler scales it again"});
      break;
    }
  }
}

// --- which object a pointer points into ------------------------------------

struct Base {
  const Node* object = nullptr; ///< declaration of the object
  bool interior = false;        ///< an offset was added on the way
};

/// The object the pointer value `n` points into, when every store agrees.
std::optional<Base> baseOf(const UnitFacts& unit, const Node* n, int depth = 0) {
  n = stripCasts(n);
  if (!n || depth > 6)
    return std::nullopt;
  if (n->kind == Kind::DeclRef) {
    const auto decl = unit.decls.find(n->declId);
    if (decl == unit.decls.end())
      return std::nullopt;
    if (isArray(decl->second->type) && decl->second->kind == Kind::Var)
      return Base{decl->second, false};
    if (decl->second->kind != Kind::Var)
      return std::nullopt;
    const auto writes = unit.writes.find(n->declId);
    if (writes == unit.writes.end())
      return std::nullopt;
    std::optional<Base> out;
    for (const Node* value : writes->second) {
      if (!value)
        return std::nullopt;
      if (isNullConstant(stripCasts(value)))
        continue;
      if (referencedDecl(stripCasts(value)) == n->declId)
        continue;
      const auto b = baseOf(unit, value, depth + 1);
      if (!b || (out && out->object != b->object))
        return std::nullopt;
      out = b;
    }
    return out;
  }
  if (n->kind == Kind::Unary && n->opSpelling == "&" && !n->kids.empty()) {
    const Node* x = strip(n->kids[0]);
    bool interior = false;
    while (x && (x->kind == Kind::ArraySubscript || x->kind == Kind::MemberRef) &&
           !x->kids.empty()) {
      const ir::Type* t = typeOf(x->kids[0]);
      if (t && t->isPointer)
        return std::nullopt; // p[i] or p->m: another object
      x = strip(x->kids[0]);
      interior = true;
    }
    if (!x || x->kind != Kind::DeclRef)
      return std::nullopt;
    const auto decl = unit.decls.find(x->declId);
    if (decl == unit.decls.end() || decl->second->kind == Kind::Function)
      return std::nullopt;
    const ir::Type* t = canonical(decl->second->type);
    if (decl->second->type && decl->second->kind == Kind::ParmVar && t && t->isPointer &&
        t->pointee && x != strip(n->kids[0]))
      return std::nullopt;
    return Base{decl->second, interior};
  }
  if (n->kind == Kind::Binary && (n->opSpelling == "+" || n->opSpelling == "-") &&
      n->kids.size() == 2) {
    const ir::Type* t = typeOf(n->kids[0]);
    if (!t || !(t->isPointer || isArray(t)))
      return std::nullopt;
    auto b = baseOf(unit, n->kids[0], depth + 1);
    if (b)
      b->interior = true;
    return b;
  }
  if (isCallTo(
          n, {"strchr", "strrchr", "strstr", "memchr", "wcschr", "wcsrchr", "wcsstr", "strpbrk"})) {
    auto b = baseOf(unit, arg(*n, 0), depth + 1);
    if (b)
      b->interior = true;
    return b;
  }
  return std::nullopt;
}

void differentObjects(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Binary || n->kids.size() != 2)
      continue;
    const std::string& op = n->opSpelling;
    if (op != "-" && op != "<" && op != ">" && op != "<=" && op != ">=")
      continue;
    const ir::Type* a = typeOf(n->kids[0]);
    const ir::Type* b = typeOf(n->kids[1]);
    if (!a || !b || !(a->isPointer || isArray(a)) || !(b->isPointer || isArray(b)))
      continue;
    const auto x = baseOf(unit, n->kids[0]);
    const auto y = baseOf(unit, n->kids[1]);
    if (!x || !y || x->object == y->object)
      continue;
    // Linker symbols bound one region.
    if (x->object->hasStaticStorage && y->object->hasStaticStorage && x->object->kids.empty())
      continue;
    sink.report(f, *n,
                {{469},
                 4,
                 Impact::Medium,
                 "'" + op + "' on pointers into different objects ('" + x->object->name +
                     "' and '" + y->object->name + "')"});
  }
}

void fixedAddress(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  const auto check = [&](const Node& at, const ir::Type* to, const Node* value) {
    if (!to || !to->isPointer || !value || fromMacro(unit, *stripCasts(value)))
      return;
    const Node* v = stripCasts(value);
    if (!v || v->kind != Kind::IntegerLiteral || !v->intValue || *v->intValue < 0x1000)
      return;
    // Memory-mapped registers are declared volatile.
    const ir::Type* item = pointee(to);
    if (item && item->spelling.find("volatile") != std::string::npos)
      return;
    sink.report(
        f, at,
        {{587}, 3, Impact::Medium, "a pointer is set to the fixed address " + v->stringValue});
  };
  for (const Node* n : f.nodes) {
    if (n->kind == Kind::Var && !n->kids.empty())
      check(*n, canonical(n->type), n->kids.back());
    else if (n->kind == Kind::Binary && n->opSpelling == "=" && n->kids.size() == 2)
      check(*n, typeOf(n->kids[0]), n->kids[1]);
  }
}

/// `(int *)strtoul(text, ...)`: the address comes from outside.
void parsedAddress(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  const auto parses = [](const Node* n) {
    return isCallTo(n, {"atoi", "atol", "atoll", "strtol", "strtoul", "strtoll", "strtoull"});
  };
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Cast || n->kids.empty() || !n->type || !canonical(n->type)->isPointer)
      continue;
    const Node* value = stripCasts(n->kids.back());
    bool parsed = parses(value);
    if (value && value->kind == Kind::DeclRef) {
      const auto writes = unit.writes.find(value->declId);
      parsed = writes != unit.writes.end() && !writes->second.empty();
      for (size_t i = 0; parsed && i < writes->second.size(); ++i)
        parsed = writes->second[i] && parses(stripCasts(writes->second[i]));
    }
    if (parsed)
      sink.report(
          f, *n,
          {{822, 587},
           3,
           Impact::High,
           "a number parsed from text is used as a pointer: its author chooses the address"});
  }
}

// --- casts -----------------------------------------------------------------

/// Size in bytes of the object, when it is a scalar or a record of its own.
struct Object {
  const ir::Type* type = nullptr;
  std::string name;
};

std::optional<Object> pointedObject(const UnitFacts& unit, const Node* pointer) {
  const auto base = baseOf(unit, pointer);
  if (!base || base->interior || !base->object->type)
    return std::nullopt;
  const ir::Type* t = canonical(base->object->type);
  if (!t || t->sizeBytes == 0)
    return std::nullopt;
  return Object{t, base->object->name};
}

bool storageType(const ir::Type* t) {
  // Arrays and unions are raw storage; a record may be a header of a larger one.
  return isArray(t) || isCharType(t) || t->isUnion;
}

void objectCasts(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Cast || n->kids.empty())
      continue;
    const ir::Type* to = canonical(n->type);
    if (!to || !to->isPointer)
      continue;
    const ir::Type* item = pointee(to);
    if (!item || item->sizeBytes == 0 || isCharType(item) ||
        item->canonicalKind == ir::Type::Kind::Void)
      continue;
    const auto object = pointedObject(unit, n->kids.back());
    if (!object || object->type->isPointer)
      continue;
    const ir::Type* from = object->type;
    if (isArray(from)) {
      // A byte array that cannot hold one item.
      if (isRecord(item) && element(from) && isCharType(element(from)) &&
          from->sizeBytes < item->sizeBytes)
        sink.report(f, *n,
                    {{588},
                     4,
                     Impact::High,
                     "'" + object->name + "' (" + std::to_string(from->sizeBytes) +
                         " bytes) is read as a structure of " + std::to_string(item->sizeBytes)});
      continue;
    }
    if (storageType(from) && !isCharType(from))
      continue;
    const Node* child = nullptr;
    const Node* up = f.context(n, &child);
    const bool used = up && ((up->kind == Kind::Unary && up->opSpelling == "*") ||
                             up->kind == Kind::MemberRef || up->kind == Kind::ArraySubscript);
    if (isRecord(item)) {
      if (from->sizeBytes < item->sizeBytes)
        sink.report(f, *n,
                    {{588, 843},
                     4,
                     Impact::High,
                     "'" + object->name + "' is cast to a pointer to a larger structure"});
      continue;
    }
    if (isRecord(from) || !used)
      continue; // the first member of a structure may be taken this way
    if (item->sizeBytes > from->sizeBytes) {
      sink.report(f, *n,
                  {{843},
                   4,
                   Impact::High,
                   "'" + object->name + "' (" + std::to_string(from->sizeBytes) +
                       " bytes) is accessed as a type of " + std::to_string(item->sizeBytes) +
                       " bytes"});
    } else if (item->sizeBytes == from->sizeBytes && isFloating(item) != isFloating(from)) {
      sink.report(f, *n,
                  {{843},
                   3,
                   Impact::Low,
                   "'" + object->name +
                       "' is accessed through an incompatible type (strict "
                       "aliasing); copy it with memcpy"});
    }
  }
}

/// `p = &s.first; *(int*)(p + sizeof(int)) = 5;` assumes where members lie.
void layout(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Unary || n->opSpelling != "*" || n->kids.empty())
      continue;
    const Node* x = stripCasts(n->kids[0]);
    if (!x || x->kind != Kind::Binary || (x->opSpelling != "+" && x->opSpelling != "-") ||
        x->kids.size() != 2)
      continue;
    const auto offset = constant(unit, x->kids[1]);
    if (!offset || *offset == 0)
      continue;
    // The base: the address of one scalar member or variable.
    const Node* p = stripCasts(x->kids[0]);
    if (p && p->kind == Kind::DeclRef) {
      const auto writes = unit.writes.find(p->declId);
      if (writes == unit.writes.end() || writes->second.size() != 1 || !writes->second[0])
        continue;
      p = stripCasts(writes->second[0]);
    }
    if (!p || p->kind != Kind::Unary || p->opSpelling != "&" || p->kids.empty())
      continue;
    const Node* object = strip(p->kids[0]);
    if (!object || (object->kind != Kind::DeclRef && object->kind != Kind::MemberRef))
      continue;
    const ir::Type* t = typeOf(object);
    if (!t || isArray(t) || isRecord(t) || t->isPointer || t->sizeBytes == 0)
      continue;
    if (object->kind == Kind::DeclRef) {
      const auto decl = unit.decls.find(object->declId);
      if (decl == unit.decls.end() || decl->second->kind != Kind::Var)
        continue;
    }
    sink.report(f, *n,
                {{188, 469},
                 3,
                 Impact::High,
                 "arithmetic from the address of '" + object->name +
                     "' assumes what lies next to it in memory"});
  }
}

// --- returned addresses ----------------------------------------------------

/// A local variable of automatic storage whose address `n` is.
const Node* localAddress(const UnitFacts& unit, const FunctionFacts& f, const Node* n) {
  const auto base = baseOf(unit, n);
  if (!base)
    return nullptr;
  const Node* d = base->object;
  if (d->kind != Kind::Var || d->hasStaticStorage || !inFunction(f, d))
    return nullptr;
  const ir::Type* t = canonical(d->type);
  // A reference variable names something else.
  if (t && t->kind == ir::Type::Kind::Pointer && !t->isPointer)
    return nullptr;
  return d;
}

void danglingReturn(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  const ir::Type* result = canonical(f.fn->type);
  if (!result || !result->returnType)
    return;
  result = canonical(result->returnType);
  if (!result || result->kind != ir::Type::Kind::Pointer)
    return;
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Return || n->kids.empty())
      continue;
    const Node* local = nullptr;
    if (result->isPointer) {
      local = localAddress(unit, f, n->kids[0]);
    } else { // a reference
      const Node* v = strip(n->kids[0]);
      if (v && v->kind == Kind::DeclRef) {
        const auto decl = unit.decls.find(v->declId);
        if (decl != unit.decls.end() && decl->second->kind == Kind::Var &&
            !decl->second->hasStaticStorage && inFunction(f, decl->second)) {
          const ir::Type* t = canonical(decl->second->type);
          if (t && t->kind != ir::Type::Kind::Pointer)
            local = decl->second;
        }
      }
    }
    if (local)
      sink.report(f, *n,
                  {{562},
                   4,
                   Impact::High,
                   "the address of the local '" + local->name +
                       "' is returned; it ends with the "
                       "function"});
  }
}

} // namespace

bool addPointerMisuseCheckers(analysis::CheckerRegistry& registry) {
  bool ok =
      addChecker(registry, "KGM-API-010", "SIZEOF_POINTER", "api", 4, Impact::Medium, sizeofSize);
  const auto add = [&](const char* id, const char* name, const char* category, int integrity,
                       Impact impact, FunctionPass pass) {
    ok = addChecker(registry, id, name, category, integrity, impact, pass) && ok;
  };
  add("KGM-API-011", "POINTER_SCALING", "api", 3, Impact::High, pointerScaling);
  add("KGM-PTR-001", "POINTER_DIFFERENT_OBJECTS", "ptr", 4, Impact::Medium, differentObjects);
  add("KGM-PTR-002", "FIXED_ADDRESS", "ptr", 3, Impact::Medium, fixedAddress);
  add("KGM-PTR-005", "PARSED_ADDRESS", "ptr", 3, Impact::High, parsedAddress);
  add("KGM-PTR-003", "OBJECT_TYPE_CAST", "ptr", 4, Impact::High, objectCasts);
  add("KGM-PTR-004", "LAYOUT_ASSUMPTION", "ptr", 3, Impact::High, layout);
  add("KGM-CXX-001", "DANGLING_REFERENCE", "cxx", 4, Impact::High, danglingReturn);
  return ok;
}

} // namespace kagami::checkers
