// src/kagami/checkers/flow_util.h — what the control flow and logic checkers
// (T-94) share: a walk over the functions of a TU with their source text, and
// small syntactic questions about expressions.
//
// These checkers work on the whole TU (analyzeTranslationUnit) because they
// need the source: whether a token is written or comes from a macro, and what
// stands between two statements.

#pragma once

#include "analysis/checker.h"
#include "ir/ir.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kagami::checkers::flow {

using K = ir::Node::Kind;

/// Skip parentheses, implicit wrappers and expression statements.
const ir::Node* strip(const ir::Node* n);
/// strip, and casts too.
const ir::Node* stripCasts(const ir::Node* n);

/// Pre-order over the evaluated nodes (lambda and local class bodies excluded).
void walk(const ir::Node& n, const std::function<void(const ir::Node&)>& visit);
bool any(const ir::Node& n, const std::function<bool(const ir::Node&)>& test);

bool isAssignment(const ir::Node& n); ///< =, +=, ...
bool isIncrement(const ir::Node& n);  ///< ++ / --
bool isComparison(const std::string& op);

/// Writes, calls, allocations.
bool hasSideEffects(const ir::Node& n);
/// Equal for two expressions that read the same things the same way.
std::string exprKey(const ir::Node& n);

/// One function with its source.
class Function {
 public:
  Function(const ir::TranslationUnit& tu, const ir::Node& fn, const std::string* source,
           const std::map<int, const ir::Node*>& enumConstants,
           const std::set<int>& definedFunctions);

  const ir::TranslationUnit& tu;
  const ir::Node& node;
  const ir::Node* body = nullptr;

  /// Declarations of the parameters and local variables, by declId.
  std::map<int, const ir::Node*> variables;
  std::set<int> parameters;

  /// Value of a constant expression (literals, enumerators, operators).
  /// `values` holds what is known of variables (declId → value).
  std::optional<long long> constant(const ir::Node* n,
                                    const std::map<int, long long>* values = nullptr) const;
  /// A local or parameter of scalar type that only its own name can change:
  /// not static or volatile, never address-taken, never bound to a reference.
  bool isPrivate(int declId) const;
  /// A function with a body in this TU: its address is never null.
  bool isDefinedFunction(int declId) const { return defined_.count(declId) != 0; }

  /// Source from the offset of `n` on ("" when unknown).
  std::string textAt(const ir::Node& n, size_t length) const;
  /// `n` is written where it is used: not produced by a macro body.
  bool isWritten(const ir::Node& n) const;
  const std::string* source() const { return source_; }
  /// The source between two offsets of the function's file.
  std::string between(unsigned from, unsigned to) const;
  /// Identifier tokens `name` in [from, to), members (`.name`) excluded.
  size_t mentions(const std::string& name, unsigned from, unsigned to) const;
  /// Places in [from, to) where the IR reads, writes or declares `declId`.
  size_t references(int declId, unsigned from, unsigned to) const;
  /// The source of the function mentions `declId` more often than the IR: a
  /// use is hidden in an inactive `#if` or an empty macro (assert, logging).
  bool hasHiddenUse(int declId) const;
  /// The function body contains a setjmp or inline assembly.
  bool isOpaque() const { return opaque_; }

 private:
  const std::string* source_;
  const std::map<int, const ir::Node*>& enums_;
  const std::set<int>& defined_;
  std::set<int> exposed_; ///< address taken or bound to a reference
  std::map<int, std::set<unsigned>> offsets_;
  bool opaque_ = false;
};

/// Base of the T-94 checkers: visits every function with a body that parsed
/// completely.
class FlowChecker : public analysis::Checker {
 public:
  const analysis::CheckerMeta& meta() const override { return meta_; }
  std::vector<analysis::Defect> analyzeFunction(const ir::Node&,
                                                analysis::AnalysisBudget&) override {
    return {};
  }
  std::vector<analysis::AnalysisResult>
  analyzeTranslationUnit(const ir::TranslationUnit& tu, analysis::AnalysisBudget& budget) override;

 protected:
  FlowChecker(const char* id, const char* name, const char* category, analysis::EngineKind engine,
              int integrity, analysis::Impact impact);

  virtual void check(const Function& fn, std::vector<analysis::Defect>& out) = 0;

  /// A defect of this checker at `at`, with one event.
  analysis::Defect defect(const Function& fn, const ir::Node& at, int cwe,
                          const std::string& message, const std::string& symbol = "",
                          int integrity = 0) const;

 private:
  analysis::CheckerMeta meta_;
};

} // namespace kagami::checkers::flow
