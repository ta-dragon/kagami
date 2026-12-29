// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2, §7.2; impl 0003 T-03/T-04/T-67.
// T-67: optional whole-TU lint results are merged after the per-function walk.
// T-68: styleOnly filters to EngineKind::Lint before the per-function walk.

#include "analysis/driver.h"

#include "core/path.h"
#include "ir/ir_dump.h" // collectFunctions

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <regex>
#include <set>
#include <string>

namespace kagami::analysis {

namespace {

// ---------------------------------------------------------------------------
// Anchoring: one shared pass that derives each defect's stable identity inputs
// from the IR, so that the checkers need no individual knowledge of it.
// ---------------------------------------------------------------------------

/// `file` relative to `root` with '/' separators; absolute when outside it.
std::string relativeToRoot(const std::string& file, const std::string& root) {
  return file.empty() ? ""
                      : core::projectRelative(file, core::absolutePath(root.empty() ? "." : root));
}

/// Anonymous type spellings embed "at <path>:<line>:<col>"; drop the position.
std::string withoutPositions(const std::string& s) {
  static const std::regex pattern(
      R"(\((unnamed|anonymous|lambda)( [a-z]+)? at .*?:[0-9]+:[0-9]+\))");
  return s.find(" at ") == std::string::npos ? s : std::regex_replace(s, pattern, "($1)");
}

/// Qualified name + function type + parameter types for every function node.
void collectSignatures(const ir::Node& n, const std::string& scope,
                       std::map<const ir::Node*, std::string>& out) {
  if (n.kind == ir::Node::Kind::Function) {
    std::string sig = scope + n.name + "|" + ir::typeToString(n.type) + "|";
    for (const ir::Node* k : n.kids) {
      if (k && k->kind == ir::Node::Kind::ParmVar)
        sig += ir::typeToString(k->type) + ",";
    }
    out[&n] = withoutPositions(sig);
    // Lambda bodies are functions of their own, nested in this one.
    for (const ir::Node* inner : ir::walkPreorder(const_cast<ir::Node*>(&n))) {
      if (inner->lambdaFn && inner->lambdaFn != &n)
        out.emplace(inner->lambdaFn, out[&n] + "::(lambda)");
    }
    return;
  }
  std::string inner = scope;
  if (n.kind == ir::Node::Kind::Namespace || n.kind == ir::Node::Kind::Record)
    inner += (n.name.empty() ? std::string("(anonymous)") : withoutPositions(n.name)) + "::";
  for (const ir::Node* k : n.kids) {
    if (k)
      collectSignatures(*k, inner, out);
  }
}

bool isWrapper(const ir::Node& n) {
  return (n.kind == ir::Node::Kind::ParenExpr || n.kind == ir::Node::Kind::Unexposed) &&
         n.kids.size() == 1 && n.kids.front();
}

/// Position-free structural text of a subtree.
void renderExpr(const ir::Node& n, std::string& out) {
  if (isWrapper(n)) {
    renderExpr(*n.kids.front(), out);
    return;
  }
  out += '(';
  out += n.kindName();
  if (!n.name.empty())
    out += " " + withoutPositions(n.name);
  if (!n.opSpelling.empty())
    out += " " + n.opSpelling;
  // A literal is identified by its value, so `10` and a macro for it agree.
  if (n.intValue && !n.isLineNumber)
    out += " " + std::to_string(*n.intValue);
  if (n.floatValue)
    out += " " + std::to_string(*n.floatValue);
  if (!n.stringValue.empty() && !n.intValue && !n.floatValue)
    out += " " + std::to_string(n.stringValue.size()) + ":" + n.stringValue;
  if (n.kind == ir::Node::Kind::Cast && n.type)
    out += " " + withoutPositions(ir::typeToString(n.type));
  for (const ir::Node* k : n.kids) {
    if (k)
      renderExpr(*k, out);
  }
  out += ')';
}

/// The sink's own text: statements with bodies are reduced to their head.
std::string renderSink(const ir::Node& n) {
  using K = ir::Node::Kind;
  std::string out;
  switch (n.kind) {
  case K::Function:
  case K::Var:
    return std::string("(") + n.kindName() + " " + n.name + ")";
  case K::Compound:
  case K::If:
  case K::While:
  case K::DoWhile:
  case K::For:
  case K::Switch:
    out = std::string("(") + n.kindName();
    if (!n.kids.empty() && n.kids.front())
      renderExpr(*n.kids.front(), out);
    return out + ")";
  default:
    renderExpr(n, out);
    return out;
  }
}

void collectNames(const ir::Node& n, std::set<std::string>& out) {
  if ((n.kind == ir::Node::Kind::DeclRef || n.kind == ir::Node::Kind::MemberRef ||
       n.kind == ir::Node::Kind::Var) &&
      !n.name.empty())
    out.insert(n.name);
  for (const ir::Node* k : n.kids) {
    if (k)
      collectNames(*k, out);
  }
}

struct Sink {
  const ir::Node* node = nullptr;
  const ir::Node* target = nullptr; ///< enclosing declaration or assignment
};

/// Outermost node at the defect position; else the first one on its line.
void findSink(const ir::Node& n, const ir::Node* target, const SourceLocation& loc, Sink& exact,
              Sink& line) {
  if (exact.node)
    return;
  if (n.loc.line == static_cast<unsigned>(loc.line) && (n.loc.file == loc.file)) {
    if (n.loc.col == static_cast<unsigned>(loc.column)) {
      exact = {&n, target};
      return;
    }
    if (!line.node && n.kind != ir::Node::Kind::Compound)
      line = {&n, target};
  }
  if (n.kind == ir::Node::Kind::Var ||
      (n.kind == ir::Node::Kind::Binary && !n.opSpelling.empty() && n.opSpelling.back() == '=' &&
       n.opSpelling != "==" && n.opSpelling != "!=" && n.opSpelling != "<=" &&
       n.opSpelling != ">="))
    target = &n;
  for (const ir::Node* k : n.kids) {
    if (k)
      findSink(*k, target, loc, exact, line);
  }
}

/// Heap/resource tokens ("heap2", "res1") are internal numbering.
bool isToken(const std::string& s) {
  const size_t prefix = s.rfind("heap", 0) == 0 ? 4 : s.rfind("res", 0) == 0 ? 3 : 0;
  return prefix != 0 && s.size() > prefix &&
         s.find_first_not_of("0123456789", prefix) == std::string::npos;
}

bool namesSymbol(const std::set<std::string>& names, const std::string& symbol) {
  if (symbol.empty())
    return false;
  if (names.count(symbol))
    return true;
  const size_t dot = symbol.find('.'); // "s.field": either part links it
  return dot != std::string::npos &&
         (names.count(symbol.substr(0, dot)) || names.count(symbol.substr(dot + 1)));
}

/// Events about the defect's symbols, up to and including the sink event.
std::vector<DefectEvent> causalEvents(const Defect& d, std::set<std::string> names) {
  const auto atSink = [&](const DefectEvent& e) {
    return e.loc.line == d.location.line && e.loc.column == d.location.column &&
           e.loc.file == d.location.file;
  };
  size_t sink = d.events.size();
  for (size_t i = 0; i < d.events.size(); ++i) {
    const std::string& kind = d.events[i].kind;
    if (atSink(d.events[i]) && kind != "assign" && kind != "decl" && kind != "alloc")
      sink = i; // the last reporting event at the position
  }
  const size_t end = sink < d.events.size() ? sink + 1 : d.events.size();

  // Follow object tokens of the kept symbols (aliases of one allocation).
  for (bool grew = true; grew;) {
    grew = false;
    for (size_t i = 0; i < end; ++i) {
      const DefectEvent& e = d.events[i];
      if (i != sink && !namesSymbol(names, e.symbol) && !names.count(e.value))
        continue;
      for (const std::string* s : {&e.symbol, &e.value}) {
        if (isToken(*s) && names.insert(*s).second)
          grew = true;
      }
    }
  }

  std::vector<DefectEvent> out;
  for (size_t i = 0; i < end; ++i) {
    const DefectEvent& e = d.events[i];
    if (i == sink || namesSymbol(names, e.symbol) || names.count(e.value)) {
      out.push_back(e);
      out.back().seq = static_cast<int>(out.size()) - 1;
    }
  }
  return out;
}

class Anchorer {
 public:
  Anchorer(const ir::TranslationUnit& tu, const std::vector<ir::Node*>& fns, std::string root)
      : tu_(tu), fns_(fns), root_(std::move(root)) {}

  void anchor(Defect& d) {
    if (!d.sinkAnchor.empty())
      return;                  // the checker supplied anchor and causal events itself
    if (signatures_.empty()) { // only when there is something to anchor
      if (root_.empty())
        root_ = core::fromFsPath(core::toFsPath(core::absolutePath(tu_.file)).parent_path());
      if (tu_.root)
        collectSignatures(*tu_.root, "", signatures_);
    }
    const ir::Node* fn = enclosing(d);
    const auto sig = signatures_.find(fn);
    if (d.functionSignature.empty())
      d.functionSignature = sig != signatures_.end() ? sig->second : d.function;
    if (d.definitionFile.empty())
      d.definitionFile = relativeToRoot(fn ? fn->loc.file : d.location.file, root_);

    Sink exact, line;
    if (fn)
      findSink(*fn, nullptr, d.location, exact, line);
    const Sink& sink = exact.node ? exact : line;
    std::set<std::string> names;
    std::string variable;
    if (sink.node) {
      d.sinkAnchor = renderSink(*sink.node);
      collectNames(*sink.node, names);
      if (sink.target) {
        std::set<std::string> targets;
        if (sink.target->kind == ir::Node::Kind::Var)
          targets.insert(sink.target->name);
        else if (!sink.target->kids.empty() && sink.target->kids.front())
          collectNames(*sink.target->kids.front(), targets);
        for (const std::string& t : targets)
          variable += t + ",";
        names.insert(targets.begin(), targets.end());
      }
    }
    d.sinkAnchor += "->" + variable;
    d.events = causalEvents(d, std::move(names));
  }

 private:
  /// The function node a defect belongs to: same name, preferring the one
  /// that contains the location (TU-level passes report by name only).
  const ir::Node* enclosing(const Defect& d) const {
    const ir::Node* byName = nullptr;
    const ir::Node* best = nullptr;
    for (const ir::Node* fn : fns_) {
      if (!fn || fn->name != d.function)
        continue;
      if (!byName)
        byName = fn;
      if (fn->loc.file == d.location.file &&
          fn->loc.line <= static_cast<unsigned>(d.location.line) &&
          (!best || fn->loc.line > best->loc.line))
        best = fn;
    }
    return best ? best : byName;
  }

  const ir::TranslationUnit& tu_;
  const std::vector<ir::Node*>& fns_;
  std::string root_;
  std::map<const ir::Node*, std::string> signatures_;
};

/// T-81: drop system-header findings and note where a macro was spelled.
void finishLocations(const ir::TranslationUnit& tu, const DriverOptions& options,
                     std::vector<Defect>& defects) {
  if (!options.systemHeaders) {
    defects.erase(std::remove_if(defects.begin(), defects.end(),
                                 [&](const Defect& d) {
                                   return tu.systemHeaders.count(d.location.file) != 0;
                                 }),
                  defects.end());
  }
  for (Defect& d : defects) {
    const auto it = tu.macroSpellings.find(
        std::make_tuple(d.location.file, static_cast<unsigned>(d.location.line),
                        static_cast<unsigned>(d.location.column)));
    if (it != tu.macroSpellings.end())
      d.notes.push_back("in macro expansion; spelled at " +
                        it->second.file.substr(it->second.file.find_last_of("/\\") + 1) + ":" +
                        std::to_string(it->second.line));
  }
}

bool hasBody(const ir::Node& fn) {
  return std::any_of(fn.kids.begin(), fn.kids.end(),
                     [](const ir::Node* k) { return k && k->kind == ir::Node::Kind::Compound; });
}

} // namespace

DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options) {
  DriverResult out;

  const auto enabled = registry.enabled();
  std::vector<Checker*> checkers;
  for (Checker* c : enabled) {
    // T-68 style-only is the lint/AST pass: symbolic/dataflow/taint checkers
    // are filtered out before budget derivation, preserving registry order.
    if (!options.styleOnly || c->meta().engine == EngineKind::Lint)
      checkers.push_back(c);
  }
  if (checkers.empty())
    return out; // nothing to run

  AnalysisBudget budget = options.budget;
  if (budget.steps == 0)
    budget = budgetForLevel(options.level);

  std::vector<ir::Node*> fns = ir::collectFunctions(tu);

  // TU-level lint/reachability passes run once per TU, independently of the
  // per-function symbolic budget. Existing checkers use the default empty hook.
  std::vector<AnalysisResult> tuResults;
  for (Checker* c : checkers) {
    auto results = c->analyzeTranslationUnit(tu, budget);
    for (AnalysisResult& result : results) {
      if (!result.defects.empty())
        tuResults.push_back(std::move(result));
    }
  }

  for (ir::Node* fn : fns) {
    if (!fn || (fn->isSystemHeader && !options.systemHeaders))
      continue;
    AnalysisResult r;
    r.function = fn->name;
    r.file = fn->loc.file;
    for (Checker* c : checkers) {
      for (Defect d : c->analyzeFunction(*fn, budget))
        r.defects.push_back(std::move(d));
    }
    finishLocations(tu, options, r.defects);
    const bool body = hasBody(*fn);
    if (body || !r.defects.empty())
      out.results.push_back(std::move(r));
    if (body)
      ++out.functionsAnalyzed;
    if (budget.exhausted()) {
      out.budgetExhausted = true;
      break; // partial results (spec 02 §7.2)
    }
  }

  // Merge whole-TU results into the matching per-function rows. If the budget
  // stopped before that function, preserve the TU-only row instead of dropping
  // the style finding. Checker registration order makes unmatched rows deterministic.
  for (AnalysisResult& tuResult : tuResults) {
    finishLocations(tu, options, tuResult.defects);
    if (tuResult.defects.empty())
      continue;
    bool merged = false;
    for (AnalysisResult& result : out.results) {
      if (result.function != tuResult.function)
        continue;
      for (Defect& defect : tuResult.defects)
        result.defects.push_back(std::move(defect));
      merged = true;
      break;
    }
    if (!merged)
      out.results.push_back(std::move(tuResult));
  }

  Anchorer anchorer(tu, fns, options.projectRoot);
  for (AnalysisResult& result : out.results) {
    for (Defect& defect : result.defects)
      anchorer.anchor(defect);
  }
  return out;
}

} // namespace kagami::analysis
