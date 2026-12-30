// src/kagami/checkers/ast_checker.cpp — facts and helpers of the AST checkers.

#include "checkers/ast_checker.h"

#include "ir/ir_dump.h"
#include "midend/int_type.h"

#include <cstring>
#include <memory>

namespace kagami::checkers::ast {

namespace {

bool isWrapper(const Node& n) {
  return (n.kind == Kind::ParenExpr || n.kind == Kind::Unexposed) && n.kids.size() == 1 &&
         n.kids.front();
}

void collect(const Node* n, const Node* parent, FunctionFacts& f) {
  if (!n || n->kind == Kind::Function)
    return;
  f.nodes.push_back(n);
  f.parents.emplace(n, parent);
  if (n->kind == Kind::Call)
    f.calls.push_back(n);
  for (const Node* k : n->kids)
    collect(k, n, f);
}

FunctionFacts functionFacts(const Node& fn) {
  FunctionFacts f;
  f.fn = &fn;
  for (const Node* k : fn.kids)
    collect(k, &fn, f);
  return f;
}

void noteWrites(const Node* n, UnitFacts& unit) {
  if (!n)
    return;
  if (n->kind == Kind::Var || n->kind == Kind::ParmVar) {
    if (n->declId >= 0) {
      unit.decls.emplace(n->declId, n);
      if (n->kind == Kind::Var && !n->kids.empty())
        unit.writes[n->declId].push_back(n->kids.back());
    }
  } else if (n->kind == Kind::Binary && n->kids.size() == 2 && !n->opSpelling.empty() &&
             n->opSpelling.back() == '=' && n->opSpelling != "==" && n->opSpelling != "!=" &&
             n->opSpelling != "<=" && n->opSpelling != ">=") {
    const int id = referencedDecl(n->kids[0]);
    if (id >= 0)
      unit.writes[id].push_back(n->opSpelling == "=" ? n->kids[1] : nullptr);
  } else if (n->kind == Kind::Unary && !n->kids.empty() &&
             (n->opSpelling == "++" || n->opSpelling == "--" || n->opSpelling == "&")) {
    const int id = referencedDecl(n->kids[0]);
    if (id >= 0)
      unit.writes[id].push_back(nullptr);
  }
  for (const Node* k : n->kids)
    noteWrites(k, unit);
  for (const Node* k : n->localMethods)
    noteWrites(k, unit);
  noteWrites(n->lambdaFn, unit);
}

/// As the driver does: an error inside a function spoils that one, an error
/// outside all of them (or a fatal one) every function.
std::set<const Node*> incompleteFunctions(const ir::TranslationUnit& tu,
                                          const std::vector<const Node*>& fns) {
  std::set<const Node*> out;
  for (const ir::Diagnostic& d : tu.diagnostics) {
    if (d.severity != ir::Diagnostic::Severity::Error &&
        d.severity != ir::Diagnostic::Severity::Fatal)
      continue;
    bool inside = false;
    for (const Node* fn : fns) {
      if (fn->loc.offset <= d.loc.offset && d.loc.offset <= fn->endOffset &&
          fn->loc.file == d.loc.file) {
        inside = true;
        out.insert(fn);
      }
    }
    if (!inside || d.severity == ir::Diagnostic::Severity::Fatal)
      return {fns.begin(), fns.end()};
  }
  return out;
}

class AstChecker final : public analysis::Checker {
 public:
  AstChecker(analysis::CheckerMeta meta, FunctionPass function, UnitPass unit)
      : meta_(std::move(meta)), function_(function), unit_(unit) {}

  const analysis::CheckerMeta& meta() const override { return meta_; }

  std::vector<analysis::Defect> analyzeFunction(const Node&, analysis::AnalysisBudget&) override {
    return {};
  }

  std::vector<analysis::AnalysisResult> analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                                               analysis::AnalysisBudget&) override {
    std::vector<analysis::AnalysisResult> out;
    if (!tu.root || !tu.arena)
      return out;
    UnitFacts unit;
    unit.tu = &tu;
    noteWrites(tu.root, unit);
    for (const Node* fn : ir::collectFunctions(tu)) {
      if (!fn || fn->declId < 0)
        continue;
      bool body = false;
      for (const Node* k : fn->kids)
        body = body || (k && k->kind == Kind::Compound);
      if (body) {
        unit.decls[fn->declId] = fn;
        if (!fn->isSystemHeader)
          unit.functions.push_back(fn);
      } else {
        unit.decls.emplace(fn->declId, fn);
      }
    }
    Sink sink(meta_, out);
    if (function_) {
      const std::set<const Node*> incomplete = incompleteFunctions(tu, unit.functions);
      for (const Node* fn : unit.functions) {
        FunctionFacts facts = functionFacts(*fn);
        facts.incomplete = incomplete.count(fn) != 0;
        function_(unit, facts, sink);
      }
    }
    if (unit_)
      unit_(unit, sink);
    return out;
  }

 private:
  analysis::CheckerMeta meta_;
  FunctionPass function_;
  UnitPass unit_;
};

} // namespace

const Node* FunctionFacts::context(const Node* n, const Node** child) const {
  const Node* up = parent(n);
  while (up && isWrapper(*up)) {
    n = up;
    up = parent(up);
  }
  if (child)
    *child = n;
  return up;
}

const Node* strip(const Node* n) {
  while (n && isWrapper(*n))
    n = n->kids.front();
  return n;
}

const Node* stripCasts(const Node* n) {
  for (n = strip(n); n && n->kind == Kind::Cast && !n->kids.empty(); n = strip(n)) {
    n = n->kids.back();
  }
  return n;
}

std::string calleeName(const Node& call) {
  if (call.kind != Kind::Call || call.kids.empty())
    return "";
  const Node* callee = strip(call.kids.front());
  if (!callee || callee->kind != Kind::DeclRef)
    return "";
  const std::string& name = callee->name;
  // The builtin spellings glibc and MSVC macros expand to.
  if (name.rfind("__builtin___", 0) == 0 && name.size() > 16 &&
      name.compare(name.size() - 4, 4, "_chk") == 0)
    return name.substr(12, name.size() - 16);
  if (name.rfind("__builtin_", 0) == 0)
    return name.substr(10);
  return name;
}

const Node* arg(const Node& call, size_t i) {
  return call.kind == Kind::Call && i + 1 < call.kids.size() ? call.kids[i + 1] : nullptr;
}

size_t argCount(const Node& call) { return call.kids.empty() ? 0 : call.kids.size() - 1; }

bool isCallTo(const Node* n, std::initializer_list<const char*> names) {
  n = strip(n);
  if (!n || n->kind != Kind::Call)
    return false;
  const std::string callee = calleeName(*n);
  for (const char* name : names) {
    if (callee == name)
      return true;
  }
  return false;
}

int referencedDecl(const Node* n) {
  n = strip(n);
  return n && n->kind == Kind::DeclRef ? n->declId : -1;
}

std::optional<long long> constant(const UnitFacts& unit, const Node* n) {
  n = strip(n);
  if (!n)
    return std::nullopt;
  switch (n->kind) {
  case Kind::IntegerLiteral:
  case Kind::CharacterLiteral:
  case Kind::BoolLiteral:
  case Kind::NullLiteral:
    return n->intValue;
  case Kind::SizeOf:
    return n->sizeValue;
  case Kind::DeclRef: {
    const Node* target = n->refId >= 0 ? unit.tu->arena->node(n->refId) : nullptr;
    if (target && target->kind == Kind::EnumConstant)
      return target->intValue;
    return std::nullopt;
  }
  case Kind::Cast:
    return n->kids.empty() ? std::nullopt : constant(unit, n->kids.back());
  case Kind::Unary: {
    if (n->kids.size() != 1)
      return std::nullopt;
    const auto v = constant(unit, n->kids[0]);
    if (!v)
      return v;
    if (n->opSpelling == "-")
      return static_cast<long long>(0ULL - static_cast<unsigned long long>(*v));
    if (n->opSpelling == "~")
      return ~*v;
    if (n->opSpelling == "!")
      return !*v;
    if (n->opSpelling == "+")
      return v;
    return std::nullopt;
  }
  case Kind::Binary: {
    if (n->kids.size() != 2)
      return std::nullopt;
    const auto a = constant(unit, n->kids[0]);
    const auto b = constant(unit, n->kids[1]);
    if (!a || !b)
      return std::nullopt;
    const auto ua = static_cast<unsigned long long>(*a);
    const auto ub = static_cast<unsigned long long>(*b);
    const std::string& op = n->opSpelling;
    if (op == "|")
      return *a | *b;
    if (op == "&")
      return *a & *b;
    if (op == "^")
      return *a ^ *b;
    if (op == "+")
      return static_cast<long long>(ua + ub);
    if (op == "-")
      return static_cast<long long>(ua - ub);
    if (op == "*")
      return static_cast<long long>(ua * ub);
    if (op == "<<" && ub < 64)
      return static_cast<long long>(ua << ub);
    if (op == ">>" && ub < 64)
      return *a >> *b;
    return std::nullopt;
  }
  default:
    return std::nullopt;
  }
}

std::optional<std::string> literalText(const Node* n) {
  n = strip(n);
  if (!n || n->kind != Kind::StringLiteral)
    return std::nullopt;
  const std::string& s = n->stringValue;
  std::string out;
  size_t i = 0;
  bool any = false;
  while (i < s.size()) {
    if (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r') {
      ++i;
      continue;
    }
    for (const char* prefix : {"u8", "L", "u", "U"}) {
      const size_t len = std::strlen(prefix);
      if (s.compare(i, len, prefix) == 0 && i + len < s.size() && s[i + len] == '"') {
        i += len;
        break;
      }
    }
    if (s[i] != '"')
      return std::nullopt;
    for (++i; i < s.size() && s[i] != '"'; ++i) {
      if (s[i] == '\\' && i + 1 < s.size())
        out += s[i++];
      out += s[i];
    }
    if (i >= s.size())
      return std::nullopt;
    ++i;
    any = true;
  }
  if (!any)
    return std::nullopt;
  return out;
}

const ir::Type* canonical(const ir::Type* t) {
  // The canonical type of a dependent type is that type: `base` may be itself.
  for (int depth = 0;
       depth < 8 && t && t->base && t->base != t &&
       (t->kind == ir::Type::Kind::Typedef || t->kind == ir::Type::Kind::Elaborated ||
        t->kind == ir::Type::Kind::Dependent);
       ++depth)
    t = t->base;
  return t;
}

const ir::Type* typeOf(const Node* n) {
  while (n && !n->type && !n->kids.empty() &&
         (n->kind == Kind::ParenExpr || n->kind == Kind::Unexposed))
    n = n->kids.front();
  return n ? canonical(n->type) : nullptr;
}

const ir::Type* pointee(const ir::Type* t) {
  t = canonical(t);
  return t && t->kind == ir::Type::Kind::Pointer ? canonical(t->pointee) : nullptr;
}

const ir::Type* element(const ir::Type* t) {
  t = canonical(t);
  return t && isArray(t) ? canonical(t->elementType) : nullptr;
}

bool isArray(const ir::Type* t) {
  t = canonical(t);
  return t && (t->kind == ir::Type::Kind::Array || t->kind == ir::Type::Kind::ConstantArray ||
               t->kind == ir::Type::Kind::IncompleteArray);
}

bool isRecord(const ir::Type* t) { return t && t->canonicalKind == ir::Type::Kind::Record; }

bool isCharType(const ir::Type* t) {
  if (!t)
    return false;
  const auto k = t->canonicalKind;
  return k == ir::Type::Kind::Char || k == ir::Type::Kind::SChar || k == ir::Type::Kind::UChar;
}

bool isWideChar(const ir::Type* t) { return t && t->canonicalKind == ir::Type::Kind::WChar; }

bool isInteger(const ir::Type* t) {
  if (!t)
    return false;
  const auto k = t->canonicalKind;
  return (k >= ir::Type::Kind::Bool && k <= ir::Type::Kind::UInt128) ||
         (k >= ir::Type::Kind::WChar && k <= ir::Type::Kind::Char32) || k == ir::Type::Kind::Enum;
}

bool isFloating(const ir::Type* t) {
  if (!t)
    return false;
  const auto k = t->canonicalKind;
  return k == ir::Type::Kind::Float || k == ir::Type::Kind::Double ||
         k == ir::Type::Kind::LongDouble;
}

bool fromMacro(const UnitFacts& unit, const Node& n) {
  return unit.tu->macroSpellings.count(std::make_tuple(n.loc.file, n.loc.line, n.loc.col)) != 0;
}

bool isDiscarded(const FunctionFacts& f, const Node* call) {
  const Node* child = nullptr;
  const Node* up = f.context(call, &child);
  if (!up)
    return false;
  size_t index = 0;
  while (index < up->kids.size() && up->kids[index] != child)
    ++index;
  switch (up->kind) {
  case Kind::Compound:
  case Kind::Label:
  case Kind::Default:
  case Kind::Attributed:
  case Kind::ExprStmt:
    return true;
  case Kind::Case:
    return index + 1 == up->kids.size();
  case Kind::If:
    return index >= (up->stringValue == "i" ? 2U : 1U);
  case Kind::While:
  case Kind::Switch:
  case Kind::ForRange:
    return index + 1 == up->kids.size();
  case Kind::DoWhile:
    return index == 0;
  case Kind::For:
    if (index + 1 == up->kids.size())
      return true;
    if (index < up->stringValue.size())
      return up->stringValue[index] != 'c';
    return up->kids.size() == 4 && index != 1;
  case Kind::Binary:
    // The left side of a comma; the right side goes where the comma goes.
    if (up->opSpelling != ",")
      return false;
    return index == 0 || isDiscarded(f, up);
  default:
    return false;
  }
}

void Sink::report(const std::string& function, const ir::SourceLocation& loc, Finding f) {
  if (!loc.valid() || f.cwe.empty())
    return;
  if (!seen_.emplace(loc.file, loc.line, loc.col).second)
    return;
  analysis::Defect d;
  d.checker.id = meta_.id;
  d.checker.name = meta_.name;
  d.taxonomy.cwe = std::move(f.cwe);
  d.integrity = f.integrity;
  d.impact = f.impact;
  d.location.file = loc.file;
  d.location.line = static_cast<int>(loc.line);
  d.location.column = static_cast<int>(loc.col);
  d.function = function;
  d.notes.push_back(std::move(f.message));
  for (analysis::AnalysisResult& r : out_) {
    if (r.function == function && r.file == loc.file) {
      r.defects.push_back(std::move(d));
      return;
    }
  }
  analysis::AnalysisResult r;
  r.function = function;
  r.file = loc.file;
  r.defects.push_back(std::move(d));
  out_.push_back(std::move(r));
}

bool addChecker(analysis::CheckerRegistry& registry, const char* id, const char* name,
                const char* category, int integrity, analysis::Impact impact, FunctionPass function,
                UnitPass unit, analysis::EngineKind engine) {
  analysis::CheckerMeta meta;
  meta.id = id;
  meta.name = name;
  meta.category = category;
  meta.engine = engine;
  meta.integrity = integrity;
  meta.impact = impact;
  return registry.add(std::make_unique<AstChecker>(std::move(meta), function, unit));
}

} // namespace kagami::checkers::ast
