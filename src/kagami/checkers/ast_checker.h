// src/kagami/checkers/ast_checker.h — base of the checkers that need only the
// AST and constant values (impl 0003 T-93): API misuse and insecure settings.
//
// A pass sees one function at a time together with facts about the whole
// translation unit (who writes which declaration). It does not follow paths:
// where the answer depends on the order of statements it stays silent.

#pragma once

#include "analysis/checker.h"
#include "ir/ir.h"

#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace kagami::checkers::ast {

using Node = ir::Node;
using Kind = ir::Node::Kind;

/// What the translation unit says about its declarations.
struct UnitFacts {
  const ir::TranslationUnit* tu = nullptr;
  std::vector<const Node*> functions;         ///< with a body, outside system headers
  std::unordered_map<int, const Node*> decls; ///< declId → Var / ParmVar / Function
  /// declId of a variable → every value stored into it (initializer, `=`).
  /// nullptr: a store whose value is not an expression (`+=`, `++`, `&x`).
  std::unordered_map<int, std::vector<const Node*>> writes;
};

/// One function: its nodes in source order and their parents.
struct FunctionFacts {
  const Node* fn = nullptr;
  std::vector<const Node*> nodes; ///< pre-order, evaluated operands only
  std::unordered_map<const Node*, const Node*> parents;
  std::vector<const Node*> calls;
  /// A compile error may have left types or declarations wrong here.
  bool incomplete = false;

  const Node* parent(const Node* n) const {
    const auto it = parents.find(n);
    return it == parents.end() ? nullptr : it->second;
  }
  /// The first ancestor that is not a ParenExpr or implicit wrapper; `child`
  /// receives the child of it that leads to `n`.
  const Node* context(const Node* n, const Node** child = nullptr) const;
};

// --- expressions -----------------------------------------------------------

/// Without parentheses and implicit wrappers.
const Node* strip(const Node* n);
/// Also without explicit casts.
const Node* stripCasts(const Node* n);
/// Name of the called function, or "" (member calls, function pointers).
std::string calleeName(const Node& call);
/// Argument `i` (0-based) of a call, or null.
const Node* arg(const Node& call, size_t i);
size_t argCount(const Node& call);
bool isCallTo(const Node* n, std::initializer_list<const char*> names);
/// declId of a plain variable reference (after wrappers), else -1.
int referencedDecl(const Node* n);
/// Constant value: literals, enumerators, sizeof and arithmetic on them.
std::optional<long long> constant(const UnitFacts& unit, const Node* n);
/// The text of a narrow or wide string literal; nullopt when the spelling
/// holds anything but quoted pieces (a macro between them).
std::optional<std::string> literalText(const Node* n);
/// Static type of an expression (null when unknown).
const ir::Type* typeOf(const Node* n);
/// Through typedefs, `elaborated` and `auto`.
const ir::Type* canonical(const ir::Type* t);
const ir::Type* pointee(const ir::Type* t);
const ir::Type* element(const ir::Type* t);
bool isArray(const ir::Type* t);
bool isRecord(const ir::Type* t);
bool isCharType(const ir::Type* t);
bool isWideChar(const ir::Type* t);
bool isInteger(const ir::Type* t);
bool isFloating(const ir::Type* t);
/// True when the node or a descendant satisfies `pred`.
template <typename Pred> bool anyOf(const Node* n, Pred pred) {
  if (!n)
    return false;
  if (pred(*n))
    return true;
  for (const Node* k : n->kids) {
    if (anyOf(k, pred))
      return true;
  }
  return false;
}
/// Source position came out of a macro.
bool fromMacro(const UnitFacts& unit, const Node& n);
/// The result of the expression statement is dropped (and not cast to void).
bool isDiscarded(const FunctionFacts& f, const Node* call);

// --- reporting -------------------------------------------------------------

struct Finding {
  std::vector<int> cwe;
  int integrity = 3;
  analysis::Impact impact = analysis::Impact::Medium;
  std::string message;
};

class Sink {
 public:
  Sink(const analysis::CheckerMeta& meta, std::vector<analysis::AnalysisResult>& out)
      : meta_(meta), out_(out) {}
  void report(const std::string& function, const ir::SourceLocation& loc, Finding f);
  void report(const FunctionFacts& fn, const Node& at, Finding f) {
    report(fn.fn->name, at.loc, std::move(f));
  }

 private:
  const analysis::CheckerMeta& meta_;
  std::vector<analysis::AnalysisResult>& out_;
  std::set<std::tuple<std::string, unsigned, unsigned>> seen_;
};

/// A pass over one function, and optionally one over the unit as a whole.
using FunctionPass = void (*)(const UnitFacts&, const FunctionFacts&, Sink&);
using UnitPass = void (*)(const UnitFacts&, Sink&);

/// Register one AST checker. False when the id is taken.
bool addChecker(analysis::CheckerRegistry& registry, const char* id, const char* name,
                const char* category, int integrity, analysis::Impact impact, FunctionPass function,
                UnitPass unit = nullptr,
                analysis::EngineKind engine = analysis::EngineKind::Dataflow);

} // namespace kagami::checkers::ast
