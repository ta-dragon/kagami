// src/kagami/checkers/api_call.cpp — calls whose arguments do not fit: format
// strings (685, 686, 688), calls through another signature, swapped arguments
// of memset (628), overlapping copies (475) and path buffers that are too
// small (785).

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

#include <cctype>
#include <map>

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

// --- format strings --------------------------------------------------------

struct Format {
  size_t at; ///< position of the format
  bool scan;
};

std::optional<Format> formatOf(std::string name) {
  static const std::map<std::string, Format> table = {
      {"printf", {0, false}},    {"fprintf", {1, false}},    {"dprintf", {1, false}},
      {"sprintf", {1, false}},   {"snprintf", {2, false}},   {"syslog", {1, false}},
      {"wprintf", {0, false}},   {"fwprintf", {1, false}},   {"swprintf", {2, false}},
      {"_snprintf", {2, false}}, {"_snwprintf", {2, false}}, {"sprintf_s", {2, false}},
      {"printf_s", {0, false}},  {"fprintf_s", {1, false}},  {"scanf", {0, true}},
      {"fscanf", {1, true}},     {"sscanf", {1, true}},      {"wscanf", {0, true}},
      {"fwscanf", {1, true}},    {"swscanf", {1, true}}};
  if (name.rfind("__isoc99_", 0) == 0)
    name = name.substr(9);
  if (name.rfind("__mingw_", 0) == 0)
    name = name.substr(8);
  const auto it = table.find(name);
  if (it == table.end())
    return std::nullopt;
  return it->second;
}

struct Conversion {
  char kind = 0;      ///< conversion character; '*' for a width or precision
  std::string length; ///< hh h l ll z j t L
  bool suppressed = false;
};

std::optional<std::vector<Conversion>> parseFormat(const std::string& s, bool scan) {
  std::vector<Conversion> out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%')
      continue;
    if (++i >= s.size())
      return std::nullopt;
    if (s[i] == '%')
      continue;
    Conversion c;
    if (scan && s[i] == '*') {
      c.suppressed = true;
      ++i;
    }
    while (i < s.size() && std::string("-+ #0'").find(s[i]) != std::string::npos && !scan)
      ++i;
    for (int part = 0; part < 2; ++part) {
      if (i < s.size() && s[i] == '*' && !scan) {
        out.push_back({'*', "", false});
        ++i;
      }
      while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
        ++i;
      if (i < s.size() && s[i] == '$')
        return std::nullopt; // positional arguments
      if (part == 0 && i < s.size() && s[i] == '.')
        ++i;
      else
        break;
    }
    while (i < s.size() && std::string("hljztLqm").find(s[i]) != std::string::npos) {
      if (scan && s[i] == 'm') {
        ++i;
        continue;
      }
      if (s[i] == 'm')
        break;
      c.length += s[i++];
    }
    if (i < s.size() && s[i] == 'I')
      return std::nullopt; // MSVC %I64d
    if (i >= s.size() || std::string("diouxXfFeEgGaAcspnSCm[").find(s[i]) == std::string::npos)
      return std::nullopt;
    c.kind = s[i];
    if (c.kind == '[') { // a scan set
      size_t j = i + 1;
      if (j < s.size() && s[j] == '^')
        ++j;
      if (j < s.size() && s[j] == ']')
        ++j;
      while (j < s.size() && s[j] != ']')
        ++j;
      i = j;
    }
    if (c.kind == 'm' && !scan)
      continue; // glibc: errno text, no argument
    if (!c.suppressed)
      out.push_back(c);
  }
  return out;
}

bool isFunction(const ir::Type* t) { return t->canonicalKind == ir::Type::Kind::Function; }

/// What is wrong with passing `arg` for conversion `c`, or "".
std::string mismatch(const UnitFacts& unit, const Conversion& c, const Node* arg, bool scan,
                     bool wide) {
  const ir::Type* t = typeOf(strip(arg)); // an explicit cast decides the type
  if (!t || t->canonicalKind == ir::Type::Kind::Dependent ||
      t->canonicalKind == ir::Type::Kind::Unresolved)
    return "";
  const bool pointer = t->isPointer || isArray(t);
  const ir::Type* item = t->isPointer ? pointee(t) : element(t);
  const std::string spelled = "'%" + c.length + std::string(1, c.kind) + "'";
  const auto wrong = [&](const std::string& wanted) {
    return spelled + " wants " + wanted + ", not '" + t->spelling + "'";
  };
  if (c.kind == '*')
    return isInteger(t) && t->sizeBytes <= 4 ? "" : wrong("an int width");
  if (scan) {
    if (!pointer)
      return wrong("a pointer (is '&' missing?)");
    if (!item || item->canonicalKind == ir::Type::Kind::Void)
      return "";
    if (c.kind == 's' || c.kind == 'c' || c.kind == '[' || c.kind == 'S' || c.kind == 'C') {
      if (!wide && c.length.empty() && c.kind != 'S' && c.kind != 'C' && !isCharType(item))
        return wrong("a char buffer");
      return "";
    }
    if (std::string("fFeEgGaA").find(c.kind) != std::string::npos) {
      const auto want = c.length == "l"   ? ir::Type::Kind::Double
                        : c.length == "L" ? ir::Type::Kind::LongDouble
                                          : ir::Type::Kind::Float;
      return item->canonicalKind == want ? ""
                                         : wrong(c.length == "l"   ? "a double*"
                                                 : c.length == "L" ? "a long double*"
                                                                   : "a float*");
    }
    if (c.kind == 'p')
      return "";
    if (!isInteger(item))
      return wrong("a pointer to an integer");
    const unsigned size = c.length == "hh"   ? 1
                          : c.length == "h"  ? 2
                          : c.length.empty() ? 4
                          : c.length == "ll" ? 8
                                             : item->sizeBytes; // l z j t
    return item->sizeBytes == 0 || item->sizeBytes == size
               ? ""
               : wrong("a pointer to " + std::to_string(size) + " bytes");
  }
  switch (c.kind) {
  case 's':
  case 'S':
    if (!pointer)
      return wrong("a string");
    if (wide || c.kind == 'S' || !item)
      return "";
    if (c.length == "l")
      return isWideChar(item) || isInteger(item) ? "" : wrong("a wide string");
    return isCharType(item) || item->canonicalKind == ir::Type::Kind::Void ? ""
                                                                           : wrong("a char string");
  case 'p':
    return pointer || (isInteger(t) && constant(unit, arg) == 0) || isFunction(t)
               ? ""
               : wrong("a pointer");
  case 'n':
    return pointer ? "" : wrong("an int*");
  case 'f':
  case 'F':
  case 'e':
  case 'E':
  case 'g':
  case 'G':
  case 'a':
  case 'A':
    return isFloating(t) ? "" : wrong("a floating value");
  default:
    break;
  }
  if (!isInteger(t))
    return wrong("an integer");
  if ((c.length.empty() || c.length == "h" || c.length == "hh") && t->sizeBytes > 4)
    return wrong("an int");
  if (c.length == "ll" && t->sizeBytes != 0 && t->sizeBytes < 8)
    return wrong("a long long");
  if (c.length == "l" && c.kind != 'c' &&
      (t->canonicalKind == ir::Type::Kind::Int || t->canonicalKind == ir::Type::Kind::UInt) &&
      !constant(unit, arg))
    return wrong("a long");
  return "";
}

void formatArguments(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    const auto format = formatOf(name);
    if (!format)
      continue;
    const Node* text = stripCasts(arg(*call, format->at));
    const auto s = literalText(text);
    if (!s)
      continue;
    const auto conversions = parseFormat(*s, format->scan);
    if (!conversions)
      continue;
    // By name: where wchar_t is a typedef of an integer the type does not say.
    const bool wide = name.find("wprintf") != std::string::npos ||
                      name.find("wscanf") != std::string::npos ||
                      name.find("_snwprintf") != std::string::npos;
    const size_t first = format->at + 1;
    const size_t given = argCount(*call) > first ? argCount(*call) - first : 0;
    if (given < conversions->size()) {
      sink.report(f, *call,
                  {{685, 686},
                   4,
                   Impact::High,
                   "the format of '" + name + "' wants " + std::to_string(conversions->size()) +
                       " arguments, " + std::to_string(given) + " are given"});
      continue;
    }
    if (given > conversions->size()) {
      sink.report(f, *call,
                  {{685},
                   4,
                   Impact::Low,
                   "'" + name + "' gets " + std::to_string(given) + " arguments, its format uses " +
                       std::to_string(conversions->size())});
      continue;
    }
    if (f.incomplete)
      continue; // the types are guesses
    for (size_t i = 0; i < conversions->size(); ++i) {
      const Conversion& c = (*conversions)[i];
      const std::string why = mismatch(unit, c, arg(*call, first + i), format->scan, wide);
      if (why.empty())
        continue;
      const bool memory = format->scan || c.kind == 's' || c.kind == 'n';
      sink.report(f, *call,
                  {{686, 688},
                   memory ? 4 : 3,
                   memory ? Impact::High : Impact::Low,
                   "argument " + std::to_string(i + 1) + " of '" + name + "': " + why});
      break;
    }
  }
}

// --- another signature -----------------------------------------------------

/// Two scalar types whose objects must not be read as each other.
bool unrelatedScalars(const ir::Type* a, const ir::Type* b) {
  const auto scalar = [](const ir::Type* t) {
    return t && (isInteger(t) || isFloating(t)) && t->sizeBytes > 0 && !isCharType(t);
  };
  return scalar(a) && scalar(b) && (a->sizeBytes != b->sizeBytes || isFloating(a) != isFloating(b));
}

/// `f(&number)` where f takes a pointer to another kind of number.
void pointerArguments(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  if (f.incomplete)
    return;
  for (const Node* call : f.calls) {
    if (calleeName(*call).empty())
      continue;
    const auto decl = unit.decls.find(referencedDecl(call->kids.front()));
    if (decl == unit.decls.end() || decl->second->kind != Kind::Function)
      continue;
    const ir::Type* type = canonical(decl->second->type);
    for (size_t i = 0; type && i < type->paramTypes.size() && i < argCount(*call); ++i) {
      const ir::Type* given = typeOf(strip(arg(*call, i)));
      if (!given)
        continue;
      const ir::Type* from = given->isPointer ? pointee(given) : element(given);
      if (!unrelatedScalars(from, pointee(type->paramTypes[i])))
        continue;
      sink.report(f, *call,
                  {{843, 686},
                   4,
                   Impact::High,
                   "argument " + std::to_string(i + 1) + " of '" + calleeName(*call) + "' is a '" +
                       given->spelling + "' where a '" + type->paramTypes[i]->spelling +
                       "' is expected"});
      break;
    }
  }
}

/// `((void (*)(int))f)(1)` where f takes something else.
void signatureMismatch(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  pointerArguments(unit, f, sink);
  for (const Node* call : f.calls) {
    if (call->kids.empty())
      continue;
    const Node* callee = strip(call->kids.front());
    while (callee && callee->kind == Kind::Unary && callee->opSpelling == "*" &&
           !callee->kids.empty())
      callee = strip(callee->kids[0]);
    if (!callee || callee->kind != Kind::Cast)
      continue;
    const Node* target = stripCasts(callee);
    if (target && target->kind == Kind::Unary && target->opSpelling == "&" && !target->kids.empty())
      target = strip(target->kids[0]);
    if (!target || target->kind != Kind::DeclRef)
      continue;
    const auto decl = unit.decls.find(target->declId);
    if (decl == unit.decls.end() || decl->second->kind != Kind::Function)
      continue;
    const ir::Type* real = canonical(decl->second->type);
    const ir::Type* used = pointee(canonical(callee->type));
    if (!real || !used || real->paramTypes.empty() || used->paramTypes.empty() ||
        real->paramTypes.size() == used->paramTypes.size())
      continue;
    sink.report(f, *call,
                {{685},
                 4,
                 Impact::High,
                 "'" + target->name + "' takes " + std::to_string(real->paramTypes.size()) +
                     " parameters but is called through a type with " +
                     std::to_string(used->paramTypes.size())});
  }
}

// --- memset ----------------------------------------------------------------

void memsetArguments(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    if (calleeName(*call) != "memset" || argCount(*call) != 3)
      continue;
    const Node* value = arg(*call, 1);
    const auto v = constant(unit, value);
    const auto length = constant(unit, arg(*call, 2));
    const bool sizedValue = anyOf(value, [](const Node& k) { return k.kind == Kind::SizeOf; });
    if (length == 0 && !(v && *v == 0) && !fromMacro(unit, *call))
      sink.report(f, *call,
                  {{628, 687},
                   4,
                   Impact::Medium,
                   "memset writes 0 bytes: the value and the size are swapped"});
    else if (sizedValue)
      sink.report(f, *call,
                  {{628, 687},
                   4,
                   Impact::High,
                   "the size is passed as the byte value of memset: the arguments are swapped"});
    else if (v && (*v > 255 || *v < -128))
      sink.report(f, *call,
                  {{628, 687},
                   3,
                   Impact::Medium,
                   "memset stores one byte; " + std::to_string(*v) + " does not fit"});
  }
}

// --- overlapping copies ----------------------------------------------------

struct Span {
  int decl = -1;
  std::optional<long long> offset; ///< in elements
};

Span spanOf(const UnitFacts& unit, const Node* n) {
  n = stripCasts(n);
  if (!n)
    return {};
  if (n->kind == Kind::DeclRef)
    return {n->declId, 0};
  if (n->kind == Kind::Unary && n->opSpelling == "&" && !n->kids.empty()) {
    const Node* x = strip(n->kids[0]);
    if (x && x->kind == Kind::ArraySubscript && x->kids.size() == 2 &&
        referencedDecl(x->kids[0]) >= 0)
      return {referencedDecl(x->kids[0]), constant(unit, x->kids[1])};
    return {};
  }
  if (n->kind == Kind::Binary && (n->opSpelling == "+" || n->opSpelling == "-") &&
      n->kids.size() == 2) {
    Span s = spanOf(unit, n->kids[0]);
    const auto k = constant(unit, n->kids[1]);
    if (s.offset && k)
      s.offset = n->opSpelling == "+" ? *s.offset + *k : *s.offset - *k;
    else
      s.offset.reset();
    return s;
  }
  return {};
}

void overlap(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    const bool sized =
        name == "memcpy" || name == "wmemcpy" || name == "strncpy" || name == "wcsncpy";
    const bool string =
        name == "strcpy" || name == "strcat" || name == "wcscpy" || name == "wcscat";
    if (sized || string) {
      const Span to = spanOf(unit, arg(*call, 0));
      const Span from = spanOf(unit, arg(*call, 1));
      if (to.decl < 0 || to.decl != from.decl)
        continue;
      bool certain = false;
      if (to.offset && from.offset) {
        const long long apart =
            *to.offset > *from.offset ? *to.offset - *from.offset : *from.offset - *to.offset;
        if (string) {
          certain = true;
        } else if (const auto length = constant(unit, arg(*call, 2))) {
          const ir::Type* t = typeOf(stripCasts(arg(*call, 0)));
          const ir::Type* item = t ? (t->isPointer ? pointee(t) : element(t)) : nullptr;
          const long long unitSize =
              name == "memcpy" && item && item->sizeBytes ? item->sizeBytes : 1;
          certain = *length > 0 && apart * unitSize < *length;
        }
      }
      if (certain)
        sink.report(f, *call,
                    {{475}, 4, Impact::High, "source and destination of '" + name + "' overlap"});
      continue;
    }
    // sprintf(buf, "%s...", buf)
    if (name == "sprintf" || name == "snprintf") {
      const size_t format = name == "sprintf" ? 1 : 2;
      const int to = referencedDecl(stripCasts(arg(*call, 0)));
      for (size_t i = format + 1; to >= 0 && i < argCount(*call); ++i) {
        const Node* a = stripCasts(arg(*call, i));
        const ir::Type* t = typeOf(a);
        if (referencedDecl(a) == to && t && (isArray(t) || t->isPointer))
          sink.report(f, *call,
                      {{475}, 4, Impact::Medium, "'" + name + "' reads the buffer it is writing"});
      }
    }
  }
}

// --- path buffers ----------------------------------------------------------

void pathBuffers(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    size_t at = 0;
    unsigned need = 0;
    if (name == "realpath") {
      at = 1;
      need = 4096; // PATH_MAX
    } else if (name == "getwd") {
      need = 4096;
    } else if (name == "PathAppendA" || name == "PathCombineA" || name == "PathCanonicalizeA" ||
               name == "PathAddBackslashA" || name == "PathAddExtensionA") {
      need = 260; // MAX_PATH
    } else if (name == "PathAppendW" || name == "PathCombineW" || name == "PathCanonicalizeW" ||
               name == "PathAddBackslashW" || name == "PathAddExtensionW") {
      need = 520;
    } else {
      continue;
    }
    const Node* buffer = stripCasts(arg(*call, at));
    const ir::Type* t = typeOf(buffer);
    if (!buffer || buffer->kind != Kind::DeclRef || !t || !isArray(t) || t->sizeBytes == 0 ||
        t->sizeBytes >= need)
      continue;
    sink.report(f, *call,
                {{785},
                 4,
                 Impact::High,
                 "'" + name + "' may write " + std::to_string(need) + " bytes; '" + buffer->name +
                     "' holds " + std::to_string(t->sizeBytes)});
  }
}

} // namespace

bool addCallArgumentCheckers(analysis::CheckerRegistry& registry) {
  bool ok = true;
  const auto add = [&](const char* id, const char* name, int integrity, Impact impact,
                       FunctionPass pass) {
    ok = addChecker(registry, id, name, "api", integrity, impact, pass) && ok;
  };
  add("KGM-API-012", "FORMAT_ARGUMENT_MISMATCH", 4, Impact::High, formatArguments);
  add("KGM-API-013", "CALL_SIGNATURE_MISMATCH", 4, Impact::High, signatureMismatch);
  add("KGM-API-014", "MEMSET_ARGUMENTS", 4, Impact::Medium, memsetArguments);
  add("KGM-API-005", "MEMCPY_OVERLAP", 4, Impact::High, overlap);
  add("KGM-API-015", "PATH_BUFFER_SIZE", 4, Impact::High, pathBuffers);
  return ok;
}

} // namespace kagami::checkers
