// src/kagami/checkers/api_exception.cpp — errors and exceptions that are caught
// and then nothing happens (390), handlers and throws that are too generic
// (396, 397) and class exceptions caught by value. All but the empty error
// branch are matters of style and carry a low impact.

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

bool isEmptyBlock(const Node* n) {
  return n && ((n->kind == Kind::Compound && n->kids.empty()) || n->kind == Kind::NullStmt);
}

/// The name of the class a handler or a throw names, without `const` and `&`.
std::string className(const ir::Type* t) {
  t = canonical(t);
  if (t && t->kind == ir::Type::Kind::Pointer && !t->isPointer)
    t = canonical(t->pointee);
  if (!t)
    return "";
  std::string s = t->spelling;
  for (const char* prefix : {"const ", "class ", "struct "}) {
    const std::string p = prefix;
    if (s.rfind(p, 0) == 0)
      s.erase(0, p.size());
  }
  return s;
}

bool isStdException(const std::string& name) {
  return name == "std::exception" || name == "exception";
}

/// The handler's [Var?, Compound].
const Node* handlerBody(const Node& c) { return c.kids.empty() ? nullptr : c.kids.back(); }
const Node* handlerVar(const Node& c) {
  return c.kids.size() == 2 && c.kids[0]->kind == Kind::Var ? c.kids[0] : nullptr;
}

bool isBroad(const Node& c) {
  const Node* var = handlerVar(c);
  return !var || isStdException(className(var->type));
}

void broadCatch(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  // A boundary that must not let anything out.
  if (f.fn->name == "main" || f.fn->name.rfind("~", 0) == 0)
    return;
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Catch || !isBroad(*n))
      continue;
    const bool passedOn =
        anyOf(handlerBody(*n), [](const Node& k) { return k.kind == Kind::Throw; });
    if (passedOn || isEmptyBlock(handlerBody(*n)))
      continue;
    sink.report(f, *n,
                {{396},
                 1,
                 Impact::Low,
                 handlerVar(*n) ? "catching std::exception handles unrelated errors alike"
                                : "catch(...) handles every error alike and loses what it was"});
  }
}

void emptyCatch(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Catch || !isEmptyBlock(handlerBody(*n)))
      continue;
    const bool broad = isBroad(*n);
    sink.report(f, *n,
                {{390, 391},
                 broad ? 3 : 1,
                 broad ? Impact::Medium : Impact::Low,
                 broad ? "every exception is swallowed here without a trace"
                       : "the exception is swallowed without a trace"});
  }
}

void genericThrow(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Throw || n->kids.empty())
      continue;
    const Node* value = strip(n->kids[0]);
    if (value && value->type && isStdException(className(value->type)))
      sink.report(f, *n,
                  {{397},
                   2,
                   Impact::Low,
                   "std::exception says nothing about the error; throw a derived type"});
  }
}

void catchByValue(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  (void)unit;
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::Catch)
      continue;
    const Node* var = handlerVar(*n);
    const ir::Type* t = var ? canonical(var->type) : nullptr;
    if (!t || !isRecord(t) || t->kind == ir::Type::Kind::Pointer)
      continue;
    const std::string name = className(var->type);
    // The standard bases that have derived exceptions.
    if (!isStdException(name) && name != "std::runtime_error" && name != "std::logic_error")
      continue;
    sink.report(f, *n,
                {{755},
                 2,
                 Impact::Low,
                 "'" + name +
                     "' is caught by value: a derived exception is sliced; catch by "
                     "reference"});
  }
}

bool canFail(const Node* n) {
  return isCallTo(n,
                  {"fopen",  "freopen", "fgets",  "fgetws", "fread",  "fwrite", "fclose", "malloc",
                   "calloc", "realloc", "open",   "read",   "write",  "close",  "socket", "bind",
                   "listen", "connect", "accept", "send",   "recv",   "scanf",  "fscanf", "sscanf",
                   "remove", "rename",  "chdir",  "mkdir",  "setuid", "fseek",  "system", "popen",
                   "fputs",  "puts",    "printf", "fprintf"});
}

/// `if (error) {}` (a lone `;` is MISLEADING_BLOCK): the failure is noticed and then ignored.
void emptyErrorBranch(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* n : f.nodes) {
    if (n->kind != Kind::If || n->stringValue == "i" || n->kids.size() != 2 ||
        n->kids[1]->kind != Kind::Compound || !n->kids[1]->kids.empty() || fromMacro(unit, *n))
      continue;
    // The condition tests the result of a call that can fail, written there or
    // held by a variable that only ever receives such results.
    const bool tests = anyOf(n->kids[0], [&](const Node& k) {
      if (canFail(&k))
        return true;
      if (k.kind != Kind::DeclRef)
        return false;
      const auto writes = unit.writes.find(k.declId);
      if (writes == unit.writes.end())
        return false;
      for (const Node* value : writes->second) {
        if (!value || !canFail(stripCasts(value)))
          return false;
      }
      return true;
    });
    if (!tests)
      continue;
    sink.report(
        f, *n,
        {{390}, 3, Impact::Medium, "the failure is checked and then nothing is done about it"});
  }
}

} // namespace

bool addExceptionCheckers(analysis::CheckerRegistry& registry) {
  bool ok = addChecker(registry, "KGM-LOG-016", "EMPTY_ERROR_BRANCH", "log", 3, Impact::Medium,
                       emptyErrorBranch);
  const auto lint = [&](const char* id, const char* name, int integrity, FunctionPass pass) {
    ok = addChecker(registry, id, name, "lint", integrity, Impact::Low, pass, nullptr,
                    analysis::EngineKind::Lint) &&
         ok;
  };
  lint("KGM-CXX-009", "BROAD_CATCH", 1, broadCatch);
  lint("KGM-CXX-010", "EMPTY_CATCH", 3, emptyCatch);
  lint("KGM-CXX-011", "GENERIC_THROW", 2, genericThrow);
  lint("KGM-CG-007", "CATCH_BY_REFERENCE", 2, catchByValue);
  return ok;
}

} // namespace kagami::checkers
