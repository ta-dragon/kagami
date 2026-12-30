// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2, §7.2; impl 0003 T-03/T-04/T-67.
// T-67: optional whole-TU lint results are merged after the per-function walk.
// T-68: styleOnly filters to EngineKind::Lint before the per-function walk.

#include "analysis/driver.h"

#include "analysis/anchor.h"

#include "core/path.h"
#include "engine/path_engine.h"
#include "ir/ir_dump.h" // collectFunctions
#include "midend/cfg.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>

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
    if (atSink(d.events[i]) && kind != "assign" && kind != "decl" && kind != "alloc" &&
        kind != "acquire")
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
    // The path engine supplies anchor and causal events itself.
    const bool anchored = !d.sinkAnchor.empty();
    if (anchored && !d.functionSignature.empty())
      return;
    if (root_.empty())
      root_ = core::fromFsPath(core::toFsPath(core::absolutePath(tu_.file)).parent_path());
    const ir::Node* fn = enclosing(d);
    if (d.functionSignature.empty())
      d.functionSignature =
          fn && !fn->identity.empty() ? withoutPositions(fn->identity) : d.function;
    if (d.definitionFile.empty())
      d.definitionFile = relativeToRoot(fn ? fn->loc.file : d.location.file, root_);

    if (anchored)
      return;

    Sink exact, line;
    if (fn)
      findSink(*fn, nullptr, d.location, exact, line);
    const Sink& sink = exact.node ? exact : line;
    std::set<std::string> names;
    if (sink.node) {
      d.sinkAnchor = sinkAnchorOf(*sink.node, sink.target);
      names = sinkSymbols(*sink.node, sink.target);
    } else {
      d.sinkAnchor = "->";
    }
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

/// Functions whose IR may lack statements: those with a compile error inside,
/// or all of them when an error lies outside every function (missing header).
std::set<const ir::Node*> incompleteFunctions(const ir::TranslationUnit& tu,
                                              const std::vector<ir::Node*>& fns) {
  std::set<const ir::Node*> out;
  for (const ir::Diagnostic& d : tu.diagnostics) {
    if (d.severity != ir::Diagnostic::Severity::Error &&
        d.severity != ir::Diagnostic::Severity::Fatal)
      continue;
    bool inside = false;
    for (const ir::Node* fn : fns) {
      if (fn && fn->loc.offset <= d.loc.offset && d.loc.offset <= fn->endOffset &&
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

/// Input that leaves its buffer is seen twice: as unchecked input
/// (UNTRUSTED_COPY) and as the access itself (the buffer checkers), at the
/// same place. It is one defect. For an index or a length the report that says
/// where the value came from stays; a call that cannot be told the size at all
/// (STR_FUNC_MISUSE) is the more exact one of its kind. The one that stays
/// takes over the CWEs and notes of the other.
void mergeSameCause(std::vector<Defect>& defects) {
  static constexpr std::string_view fromOutside = "KGM-TNT-005";
  static constexpr std::string_view misuse = "KGM-BUF-006";
  static constexpr std::string_view accesses[] = {"KGM-BUF-001", "KGM-BUF-002", "KGM-BUF-003",
                                                  "KGM-BUF-004", misuse};
  std::vector<bool> merged(defects.size(), false);
  for (size_t taint = 0; taint < defects.size(); ++taint) {
    if (defects[taint].checker.id != fromOutside)
      continue;
    for (size_t i = 0; i < defects.size(); ++i) {
      const SourceLocation &a = defects[taint].location, &b = defects[i].location;
      if (merged[i] || merged[taint] || a.line != b.line || a.column != b.column ||
          a.file != b.file ||
          std::find(std::begin(accesses), std::end(accesses), defects[i].checker.id) ==
              std::end(accesses))
        continue;
      const bool other = defects[i].checker.id == misuse;
      Defect& kept = defects[other ? i : taint];
      Defect& gone = defects[other ? taint : i];
      merged[other ? taint : i] = true;
      for (const int cwe : gone.taxonomy.cwe) {
        if (std::find(kept.taxonomy.cwe.begin(), kept.taxonomy.cwe.end(), cwe) ==
            kept.taxonomy.cwe.end())
          kept.taxonomy.cwe.push_back(cwe);
      }
      kept.notes.insert(kept.notes.end(), gone.notes.begin(), gone.notes.end());
      if (other && gone.events.size() > kept.events.size())
        kept.events = std::move(gone.events); // the way the input came
    }
  }
  size_t i = 0;
  std::erase_if(defects, [&](const Defect&) { return merged[i++]; });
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

  // Path checkers share one exploration per function. Its limits are per
  // function; the shared budget above is for the other passes.
  std::vector<engine::Hooks*> hooks;
  for (Checker* c : checkers) {
    if (engine::Hooks* h = c->pathHooks())
      hooks.push_back(h);
  }
  engine::RunOptions run;
  run.limits = engine::limitsForLevel(options.level);
  run.tu = &tu;
  const std::set<const ir::Node*> incomplete = incompleteFunctions(tu, fns);
  std::set<int> nullReturners;
  if (!hooks.empty()) {
    nullReturners = engine::nullReturningFunctions(fns, run);
    run.nullReturners = &nullReturners;
  }
  if (options.budget.steps != 0)
    run.budget = &budget; // an explicit budget bounds everything

  for (ir::Node* fn : fns) {
    if (!fn || (fn->isSystemHeader && !options.systemHeaders))
      continue;
    AnalysisResult r;
    r.function = fn->name;
    r.file = fn->loc.file;
    engine::RunResult explored;
    if (!hooks.empty()) {
      if (const auto cfg = midend::buildCfg(fn)) {
        run.incomplete = incomplete.count(fn) != 0;
        explored = engine::run(*cfg, *fn, hooks, run);
        r.truncated = explored.truncated;
        if (explored.truncated)
          out.truncatedFunctions.push_back(fn->name);
      }
    }
    size_t path = 0;
    for (Checker* c : checkers) {
      if (c->pathHooks()) {
        if (path < explored.defects.size()) {
          for (Defect& d : explored.defects[path])
            r.defects.push_back(std::move(d));
        }
        ++path;
        continue;
      }
      for (Defect d : c->analyzeFunction(*fn, budget))
        r.defects.push_back(std::move(d));
    }
    mergeSameCause(r.defects);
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
