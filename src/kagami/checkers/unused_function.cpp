// src/kagami/checkers/unused_function.cpp — KGM-STY-003 implementation.

#include "checkers/unused_function.h"

#include "ir/ir_dump.h"

#include <unordered_map>
#include <utility>
#include <vector>

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

constexpr size_t kNone = static_cast<size_t>(-1);

bool hasBody(const ir::Node& fn) {
  for (ir::Node* kid : fn.kids) {
    if (kid && kid->kind == ir::Node::Kind::Compound)
      return true;
  }
  return false;
}

bool knownEntryName(const std::string& name) {
  return name == "main" || name == "WinMain" || name == "DllMain" || name == "SDL_main";
}

struct FunctionIndex {
  std::unordered_map<int, size_t> byId;
  std::unordered_map<std::string, size_t> byName; // first declaration wins
};

void collectEdges(const ir::Node& node, const ir::TranslationUnit& tu, size_t from,
                  const FunctionIndex& index, std::vector<std::vector<size_t>>& edges) {
  if (node.kind == ir::Node::Kind::MemberRef && node.refId >= 0) {
    auto it = index.byId.find(node.refId);
    if (it != index.byId.end() && it->second != from)
      edges[from].push_back(it->second);
  }
  if (node.kind == ir::Node::Kind::DeclRef) {
    size_t to = kNone;
    if (node.refId >= 0 && tu.arena) {
      ir::Node* target = tu.arena->node(node.refId);
      if (target && target->kind == ir::Node::Kind::Function) {
        auto it = index.byId.find(target->id);
        if (it != index.byId.end())
          to = it->second;
      }
    }
    if (to == kNone && node.type && node.type->kind == ir::Type::Kind::Function &&
        !node.name.empty()) {
      auto it = index.byName.find(node.name);
      if (it != index.byName.end())
        to = it->second;
    }
    if (to != kNone && to != from && to < edges.size())
      edges[from].push_back(to);
    return;
  }

  if (node.kind == ir::Node::Kind::Function)
    return; // nested Function bodies are outside the v0 call graph
  for (const std::vector<ir::Node*>* list : {&node.kids, &node.unevaluatedKids}) {
    for (ir::Node* kid : *list) {
      if (kid)
        collectEdges(*kid, tu, from, index, edges);
    }
  }
  // Lambda bodies and methods of local classes count as part of the function.
  std::vector<ir::Node*> inner = node.localMethods;
  if (node.lambdaFn)
    inner.push_back(node.lambdaFn);
  for (ir::Node* fn : inner) {
    for (ir::Node* kid : fn->kids) {
      if (kid)
        collectEdges(*kid, tu, from, index, edges);
    }
  }
}

AnalysisResult unusedResult(const ir::Node& fn) {
  AnalysisResult result;
  result.function = fn.name;
  result.file = fn.loc.file;

  Defect defect;
  defect.checker.id = "KGM-STY-003";
  defect.checker.name = "UNUSED_FUNCTION";
  defect.integrity = 1;
  defect.impact = Impact::Low;
  defect.location.file = fn.loc.file;
  defect.location.line = static_cast<int>(fn.loc.line);
  defect.location.column = static_cast<int>(fn.loc.col);
  defect.function = fn.name;
  defect.notes.push_back("unused function '" + fn.name +
                         "' (no entry/export reachability in the v0 whole-TU graph)");
  result.defects.push_back(std::move(defect));
  return result;
}

} // namespace

UnusedFunctionChecker::UnusedFunctionChecker() {
  meta_.id = "KGM-STY-003";
  meta_.name = "UNUSED_FUNCTION";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "unusedFunction";
  meta_.engine = EngineKind::Lint;
  meta_.integrity = 1;
  meta_.impact = Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<Defect> UnusedFunctionChecker::analyzeFunction(const ir::Node&,
                                                           AnalysisBudget& /*budget*/) {
  // Whole-TU reachability is handled by analyzeTranslationUnit. Keeping the
  // per-function hook empty preserves the ordinary driver result rows.
  return {};
}

std::vector<AnalysisResult>
UnusedFunctionChecker::analyzeTranslationUnit(const ir::TranslationUnit& tu,
                                              AnalysisBudget& /*budget*/) {
  std::vector<AnalysisResult> out;
  if (!tu.root || !tu.arena)
    return out;

  std::vector<ir::Node*> functions = ir::collectFunctions(tu);
  if (functions.empty())
    return out;

  FunctionIndex index;
  for (size_t i = 0; i < functions.size(); ++i) {
    ir::Node* fn = functions[i];
    if (!fn || fn->id < 0)
      continue;
    index.byId.emplace(fn->id, i);
    if (!fn->name.empty())
      index.byName.emplace(fn->name, i); // deterministic first declaration wins
  }

  std::vector<std::vector<size_t>> edges(functions.size());
  for (size_t i = 0; i < functions.size(); ++i) {
    ir::Node* fn = functions[i];
    if (!fn || !hasBody(*fn))
      continue;
    for (ir::Node* kid : fn->kids) {
      if (kid && kid->kind == ir::Node::Kind::Compound)
        collectEdges(*kid, tu, i, index, edges);
    }
  }

  std::vector<bool> reachable(functions.size(), false);
  std::vector<size_t> queue;
  for (size_t i = 0; i < functions.size(); ++i) {
    const ir::Node* fn = functions[i];
    if (!fn)
      continue;
    const bool root = fn->isEntry || fn->isExported || knownEntryName(fn->name);
    if (!root)
      continue;
    reachable[i] = true;
    queue.push_back(i);
  }
  for (size_t head = 0; head < queue.size(); ++head) {
    const size_t from = queue[head];
    for (size_t to : edges[from]) {
      if (to >= functions.size() || reachable[to])
        continue;
      reachable[to] = true;
      queue.push_back(to);
    }
  }

  // Declaration order is the output order; hash maps are lookup-only and are
  // never iterated. Invalid locations and body-less prototypes are not candidates.
  for (size_t i = 0; i < functions.size(); ++i) {
    const ir::Node* fn = functions[i];
    if (!fn || !fn->loc.valid() || !fn->isInternal || fn->isEntry || fn->isExported ||
        knownEntryName(fn->name) || !hasBody(*fn) || reachable[i])
      continue;
    out.push_back(unusedResult(*fn));
  }
  return out;
}

} // namespace kagami::checkers
