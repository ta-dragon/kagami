// src/kagami/checkers/flow_util.cpp

#include "checkers/flow_util.h"

#include "core/path.h"
#include "ir/ir_dump.h" // collectFunctions

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <memory>

namespace kagami::checkers::flow {

const ir::Node* strip(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::ExprStmt) &&
         n->kids.size() == 1 && n->kids.front())
    n = n->kids.front();
  return n;
}

const ir::Node* stripCasts(const ir::Node* n) {
  n = strip(n);
  while (n && n->kind == K::Cast && !n->kids.empty() && n->kids.back())
    n = strip(n->kids.back());
  return n;
}

void walk(const ir::Node& n, const std::function<void(const ir::Node&)>& visit) {
  visit(n);
  for (const ir::Node* k : n.kids) {
    if (k)
      walk(*k, visit);
  }
  for (const ir::Node* k : n.refCaptures)
    visit(*k);
}

bool any(const ir::Node& n, const std::function<bool(const ir::Node&)>& test) {
  if (test(n))
    return true;
  for (const ir::Node* k : n.kids) {
    if (k && any(*k, test))
      return true;
  }
  return std::any_of(n.refCaptures.begin(), n.refCaptures.end(),
                     [&](const ir::Node* k) { return test(*k); });
}

bool isComparison(const std::string& op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

bool isAssignment(const ir::Node& n) {
  return n.kind == K::Binary && !n.opSpelling.empty() && n.opSpelling.back() == '=' &&
         !isComparison(n.opSpelling);
}

bool isIncrement(const ir::Node& n) {
  return n.kind == K::Unary && (n.opSpelling == "++" || n.opSpelling == "--");
}

bool hasSideEffects(const ir::Node& n) {
  return any(n, [](const ir::Node& k) {
    return isAssignment(k) || isIncrement(k) || k.kind == K::Call || k.kind == K::New ||
           k.kind == K::Delete || k.kind == K::Construct || k.kind == K::Throw ||
           k.kind == K::Lambda || (k.type && k.type->spelling.find("volatile") != std::string::npos);
  });
}

std::string exprKey(const ir::Node& n) {
  const ir::Node* s = strip(&n);
  std::string out = std::to_string(static_cast<int>(s->kind)) + ':' + s->opSpelling;
  if (s->kind == K::DeclRef || s->kind == K::MemberRef)
    out += s->declId >= 0 ? std::to_string(s->declId) : s->name;
  if (s->intValue)
    out += '#' + std::to_string(*s->intValue);
  if (s->floatValue)
    out += 'f' + std::to_string(*s->floatValue);
  if (s->sizeValue)
    out += 's' + std::to_string(*s->sizeValue);
  if (s->kind == K::StringLiteral || s->kind == K::FloatingLiteral)
    out += s->stringValue;
  if (s->kind == K::Cast && s->type)
    out += s->type->spelling;
  if (s->kind == K::SizeOf) // the operand is unevaluated: compare where it is
    for (const ir::Node* k : s->unevaluatedKids)
      out += exprKey(*k) + (k->type ? k->type->spelling : "");
  out += '(';
  for (const ir::Node* k : s->kids)
    out += (k ? exprKey(*k) : std::string("-")) + ',';
  return out + ')';
}

namespace {

bool isIdentifierStart(char c) {
  return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}
bool isIdentifier(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

/// Call `visit(token, offset, afterMemberAccess)` for every identifier of
/// [from, to) that is not in a comment or a literal.
template <class Visit>
void identifiers(const std::string& s, size_t from, size_t to, Visit visit) {
  to = std::min(to, s.size());
  char last = 0, beforeLast = 0; // the two last significant characters
  for (size_t i = from; i < to;) {
    const char c = s[i];
    if (c == '/' && i + 1 < to && s[i + 1] == '/') {
      while (i < to && s[i] != '\n')
        ++i;
    } else if (c == '/' && i + 1 < to && s[i + 1] == '*') {
      const size_t end = s.find("*/", i + 2);
      i = end == std::string::npos ? to : end + 2;
    } else if (c == '"' || c == '\'') {
      // A digit separator (1'000) is part of the number, handled below.
      for (++i; i < to && s[i] != c && s[i] != '\n'; ++i) {
        if (s[i] == '\\')
          ++i;
      }
      ++i;
      beforeLast = last;
      last = c;
    } else if (std::isdigit(static_cast<unsigned char>(c))) {
      while (i < to && (isIdentifier(s[i]) || s[i] == '\'' || s[i] == '.'))
        ++i;
      beforeLast = last;
      last = '0';
    } else if (isIdentifierStart(c)) {
      size_t end = i + 1;
      while (end < to && isIdentifier(s[end]))
        ++end;
      const bool member = last == '.' || (last == '>' && beforeLast == '-') ||
                          (last == ':' && beforeLast == ':');
      visit(s.substr(i, end - i), i, member);
      i = end;
      beforeLast = last;
      last = 'a';
    } else {
      if (!std::isspace(static_cast<unsigned char>(c))) {
        beforeLast = last;
        last = c;
      }
      ++i;
    }
  }
}

} // namespace

Function::Function(const ir::TranslationUnit& unit, const ir::Node& fn, const std::string* source,
                   const std::map<int, const ir::Node*>& enumConstants,
                   const std::set<int>& definedFunctions)
    : tu(unit), node(fn), source_(source), enums_(enumConstants), defined_(definedFunctions) {
  for (const ir::Node* k : fn.kids) {
    if (k && k->kind == K::Compound)
      body = k;
  }
  // A scalar passed by value or read is wrapped in a conversion; a bare
  // reference where a value is expected binds a C++ reference.
  const auto bind = [&](const ir::Node* n) {
    while (n && n->kind == K::ParenExpr && n->kids.size() == 1)
      n = n->kids.front();
    if (n && n->kind == K::DeclRef && n->declId >= 0)
      exposed_.insert(n->declId);
  };
  const bool cpp = unit.lang == "c++";
  std::function<void(const ir::Node&)> index = [&](const ir::Node& n) {
    if (n.declId >= 0 &&
        (n.kind == K::Var || n.kind == K::ParmVar || n.kind == K::DeclRef))
      offsets_[n.declId].insert(n.loc.offset);
    if (n.declId >= 0 && (n.kind == K::Var || n.kind == K::ParmVar)) {
      variables[n.declId] = &n;
      if (n.kind == K::ParmVar)
        parameters.insert(n.declId);
    }
    if (n.kind == K::Unary && n.opSpelling == "&" && !n.kids.empty()) {
      const ir::Node* target = stripCasts(n.kids.front());
      if (target && target->kind == K::DeclRef)
        exposed_.insert(target->declId);
    }
    if (cpp) {
      if (n.kind == K::Call || n.kind == K::Construct || n.kind == K::New ||
          n.kind == K::InitList || n.kind == K::MemberInit || n.kind == K::Return ||
          (n.kind == K::Var && n.type && n.type->canonicalKind == ir::Type::Kind::Pointer &&
           !n.type->isPointer)) {
        for (size_t i = n.kind == K::Call ? 1 : 0; i < n.kids.size(); ++i)
          bind(n.kids[i]);
      }
    }
    for (const ir::Node* k : n.refCaptures) {
      exposed_.insert(k->declId);
      index(*k);
    }
    for (const ir::Node* k : n.kids) {
      if (k)
        index(*k);
    }
    for (const ir::Node* k : n.unevaluatedKids)
      index(*k);
  };
  index(fn);
  if (source_) {
    identifiers(*source_, fn.loc.offset, fn.endOffset + 1, [&](const std::string& t, size_t, bool) {
      if (t == "setjmp" || t == "sigsetjmp" || t == "_setjmp" || t == "asm" || t == "__asm" ||
          t == "__asm__")
        opaque_ = true;
    });
  }
}

std::optional<long long> Function::constant(const ir::Node* n,
                                            const std::map<int, long long>* values) const {
  if (!n)
    return std::nullopt;
  const auto fits = [](long long v, const ir::Type* t) -> std::optional<long long> {
    if (!t || !t->bitWidth || t->bitWidth >= 64 || t->isPointer ||
        t->canonicalKind == ir::Type::Kind::Bool)
      return v;
    const long long max = t->isSigned ? (1LL << (t->bitWidth - 1)) - 1 : (1LL << t->bitWidth) - 1;
    const long long min = t->isSigned ? -max - 1 : 0;
    if (v < min || v > max)
      return std::nullopt;
    return v;
  };
  switch (n->kind) {
  case K::IntegerLiteral:
  case K::CharacterLiteral:
  case K::BoolLiteral:
  case K::NullLiteral:
    return n->intValue;
  case K::SizeOf:
    return n->sizeValue;
  case K::DeclRef: {
    if (values) {
      if (const auto known = values->find(n->declId); known != values->end())
        return known->second;
    }
    const auto it = enums_.find(n->declId);
    return it == enums_.end() ? std::nullopt : it->second->intValue;
  }
  case K::ParenExpr:
  case K::Unexposed:
    if (n->kids.size() != 1)
      return std::nullopt;
    if (const auto v = constant(n->kids.front(), values))
      return fits(*v, n->type);
    return std::nullopt;
  case K::Cast:
    if (n->kids.empty())
      return std::nullopt;
    if (const auto v = constant(n->kids.back(), values))
      return fits(*v, n->type);
    return std::nullopt;
  case K::Unary: {
    if (n->kids.size() != 1)
      return std::nullopt;
    const auto v = constant(n->kids.front(), values);
    if (!v)
      return std::nullopt;
    if (n->opSpelling == "-" && *v > -(1LL << 62))
      return fits(-*v, n->type);
    if (n->opSpelling == "+")
      return v;
    if (n->opSpelling == "~")
      return fits(~*v, n->type);
    if (n->opSpelling == "!")
      return *v == 0 ? 1 : 0;
    return std::nullopt;
  }
  case K::Binary: {
    if (n->kids.size() != 2 || isAssignment(*n))
      return std::nullopt;
    const auto a = constant(n->kids[0], values);
    const std::string& op = n->opSpelling;
    if (a && op == "&&" && !*a)
      return 0;
    if (a && op == "||" && *a)
      return 1;
    const auto b = constant(n->kids[1], values);
    if (!a || !b)
      return std::nullopt;
    const long long x = *a, y = *b, big = 1LL << 31;
    const bool small = x > -big && x < big && y > -big && y < big;
    // A comparison of a negative and an unsigned value is not what it looks.
    if (isComparison(op) && (x < 0 || y < 0)) {
      for (const ir::Node* k : n->kids) {
        const ir::Type* t = k ? k->type : nullptr;
        if (t && !t->isSigned && t->bitWidth >= 32)
          return std::nullopt;
      }
    }
    if (op == "==")
      return x == y;
    if (op == "!=")
      return x != y;
    if (op == "<")
      return x < y;
    if (op == ">")
      return x > y;
    if (op == "<=")
      return x <= y;
    if (op == ">=")
      return x >= y;
    if (op == "&&")
      return x && y;
    if (op == "||")
      return x || y;
    if (!small)
      return std::nullopt;
    if (op == "+")
      return fits(x + y, n->type);
    if (op == "-")
      return fits(x - y, n->type);
    if (op == "*")
      return fits(x * y, n->type);
    if (op == "/" && y != 0)
      return fits(x / y, n->type);
    if (op == "%" && y != 0)
      return fits(x % y, n->type);
    if (op == "&")
      return x & y;
    if (op == "|")
      return x | y;
    if (op == "^")
      return x ^ y;
    if (op == "<<" && x >= 0 && y >= 0 && y < 31)
      return fits(x << y, n->type);
    if (op == ">>" && x >= 0 && y >= 0 && y < 63)
      return x >> y;
    return std::nullopt;
  }
  default:
    return std::nullopt;
  }
}

bool Function::isPrivate(int declId) const {
  const auto it = variables.find(declId);
  if (it == variables.end() || exposed_.count(declId))
    return false;
  const ir::Node& v = *it->second;
  const ir::Type* t = v.type;
  if (v.hasStaticStorage || !t || t->spelling.find("volatile") != std::string::npos ||
      t->spelling.find("_Atomic") != std::string::npos)
    return false;
  if (t->isPointer)
    return true;
  switch (t->canonicalKind) {
  case ir::Type::Kind::Array:
  case ir::Type::Kind::ConstantArray:
  case ir::Type::Kind::IncompleteArray:
  case ir::Type::Kind::Pointer: // a reference
  case ir::Type::Kind::Record:
  case ir::Type::Kind::Unresolved:
  case ir::Type::Kind::Dependent:
  case ir::Type::Kind::Function:
  case ir::Type::Kind::Void:
    return false;
  default:
    return true;
  }
}

std::string Function::textAt(const ir::Node& n, size_t length) const {
  if (!source_ || n.loc.file != node.loc.file || n.loc.offset >= source_->size())
    return "";
  return source_->substr(n.loc.offset, length);
}

std::string Function::between(unsigned from, unsigned to) const {
  if (!source_ || from >= to || to > source_->size())
    return "";
  return source_->substr(from, to - from);
}

bool Function::isWritten(const ir::Node& n) const {
  if (!source_)
    return false;
  return !any(n, [&](const ir::Node& k) {
    if (k.loc.file != node.loc.file ||
        tu.macroSpellings.count(std::make_tuple(k.loc.file, k.loc.line, k.loc.col)))
      return true;
    if (k.kind == K::DeclRef && !k.name.empty())
      return textAt(k, k.name.size()) != k.name;
    if (k.kind == K::IntegerLiteral || k.kind == K::CharacterLiteral) {
      const std::string t = textAt(k, 1);
      return t.empty() || !(std::isdigit(static_cast<unsigned char>(t[0])) || t[0] == '\'' ||
                            t[0] == '-' || t[0] == 'L' || t[0] == 'u' || t[0] == 'U');
    }
    return false;
  });
}

size_t Function::mentions(const std::string& name, unsigned from, unsigned to) const {
  size_t count = 0;
  if (source_) {
    identifiers(*source_, from, to, [&](const std::string& t, size_t, bool member) {
      if (!member && t == name)
        ++count;
    });
  }
  return count;
}

size_t Function::references(int declId, unsigned from, unsigned to) const {
  const auto it = offsets_.find(declId);
  if (it == offsets_.end())
    return 0;
  return std::distance(it->second.lower_bound(from), it->second.lower_bound(to));
}

bool Function::hasHiddenUse(int declId) const {
  const auto it = variables.find(declId);
  if (it == variables.end())
    return true;
  const unsigned from = node.loc.offset, to = node.endOffset + 1;
  return mentions(it->second->name, from, to) > references(declId, from, to);
}

FlowChecker::FlowChecker(const char* id, const char* name, const char* category,
                         analysis::EngineKind engine, int integrity, analysis::Impact impact) {
  meta_.id = id;
  meta_.name = name;
  meta_.kind = analysis::CheckerKind::Defect;
  meta_.category = category;
  meta_.engine = engine;
  meta_.integrity = integrity;
  meta_.impact = impact;
  meta_.defaultEnabled = true;
}

analysis::Defect FlowChecker::defect(const Function& fn, const ir::Node& at, int cwe,
                                     const std::string& message, const std::string& symbol,
                                     int integrity) const {
  analysis::Defect d;
  d.checker.id = meta_.id;
  d.checker.name = meta_.name;
  d.taxonomy.cwe = {cwe};
  d.integrity = integrity ? integrity : meta_.integrity;
  d.impact = meta_.impact;
  d.location.file = at.loc.file;
  d.location.line = static_cast<int>(at.loc.line);
  d.location.column = static_cast<int>(at.loc.col);
  d.function = fn.node.name;
  d.notes.push_back(message);
  analysis::DefectEvent e;
  e.seq = 0;
  e.kind = "flow";
  e.symbol = symbol;
  e.loc = d.location;
  d.events.push_back(std::move(e));
  return d;
}

std::vector<analysis::AnalysisResult>
FlowChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget&) {
  const std::vector<ir::Node*> fns = ir::collectFunctions(tu);

  // As in the driver: after a compile error the IR may lack statements, and
  // "never read", "no way out" and the like cannot be claimed.
  std::set<const ir::Node*> incomplete;
  for (const ir::Diagnostic& d : tu.diagnostics) {
    if (d.severity != ir::Diagnostic::Severity::Error &&
        d.severity != ir::Diagnostic::Severity::Fatal)
      continue;
    bool inside = false;
    for (const ir::Node* fn : fns) {
      if (fn && fn->loc.offset <= d.loc.offset && d.loc.offset <= fn->endOffset &&
          fn->loc.file == d.loc.file) {
        inside = true;
        incomplete.insert(fn);
      }
    }
    if (!inside || d.severity == ir::Diagnostic::Severity::Fatal)
      return {};
  }

  std::map<int, const ir::Node*> enums;
  std::set<int> defined;
  std::function<void(const ir::Node&)> collect = [&](const ir::Node& n) {
    if (n.kind == K::EnumConstant && n.declId >= 0)
      enums[n.declId] = &n;
    for (const ir::Node* k : n.kids) {
      if (k)
        collect(*k);
    }
  };
  if (tu.root)
    collect(*tu.root);
  for (const ir::Node* fn : fns) {
    if (fn && fn->declId >= 0 && std::any_of(fn->kids.begin(), fn->kids.end(), [](const ir::Node* k) {
          return k && k->kind == K::Compound;
        }))
      defined.insert(fn->declId);
  }

  std::map<std::string, std::unique_ptr<std::string>> sources;
  const auto sourceOf = [&](const std::string& file) -> const std::string* {
    auto it = sources.find(file);
    if (it == sources.end()) {
      std::unique_ptr<std::string> text;
      std::ifstream in(core::toFsPath(file), std::ios::binary);
      if (in)
        text = std::make_unique<std::string>(std::istreambuf_iterator<char>(in),
                                             std::istreambuf_iterator<char>());
      it = sources.emplace(file, std::move(text)).first;
    }
    return it->second.get();
  };

  std::vector<analysis::AnalysisResult> out;
  for (const ir::Node* fn : fns) {
    if (!fn || fn->isSystemHeader || incomplete.count(fn) || tu.systemHeaders.count(fn->loc.file))
      continue;
    const Function function(tu, *fn, sourceOf(fn->loc.file), enums, defined);
    if (!function.body)
      continue;
    analysis::AnalysisResult r;
    r.function = fn->name;
    r.file = fn->loc.file;
    check(function, r.defects);
    if (!r.defects.empty())
      out.push_back(std::move(r));
  }
  return out;
}

} // namespace kagami::checkers::flow
