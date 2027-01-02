// src/kagami/analysis/driver.cpp — driver implementation.
//
// Spec trace: 02-architecture §2, §7.2; impl 0003 T-03/T-04/T-67.
// T-67: optional whole-TU lint results are merged after the per-function walk.
// T-68: styleOnly filters to EngineKind::Lint before the per-function walk.

#include "analysis/driver.h"

#include "analysis/anchor.h"

#include "core/deep_stack.h"
#include "core/path.h"
#include "engine/members.h"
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

/// The path checkers' reports of a unit. A function is explored on its own and
/// from every call of it, so one defect can be found several times: it is one
/// report per sink and cause: the most certain one, then the one of the
/// function's own exploration.
class Reports {
 public:
  explicit Reports(size_t checkers) : found_(checkers), index_(checkers) {}

  /// Add what exploring `root` found. `conditions` / `sinks`: which to take.
  void add(const ir::Node* root, engine::RunResult&& run, bool conditions, bool sinks) {
    for (size_t c = 0; c < run.defects.size() && c < found_.size(); ++c) {
      for (size_t i = 0; i < run.defects[c].size(); ++i) {
        const engine::ReportSite& site = run.sites[c][i];
        if (site.condition ? !conditions : !sinks)
          continue;
        Found next{std::move(run.defects[c][i]), site.function, site.function == root};
        const auto [it, added] =
            index_[c].emplace(std::make_pair(site.sink, site.cause), found_[c].size());
        if (added) {
          found_[c].push_back(std::move(next));
          continue;
        }
        Found& old = found_[c][it->second];
        const bool better =
            next.defect.integrity != old.defect.integrity
                ? next.defect.integrity > old.defect.integrity // input seen to arrive
            : next.own != old.own ? next.own
                                  : next.defect.events.size() < old.defect.events.size();
        if (better)
          old = std::move(next);
      }
    }
  }

  struct Found {
    Defect defect;
    const ir::Node* function; ///< contains the sink
    bool own;                 ///< found exploring that function itself
  };

  /// Per checker and function, the function's own findings first.
  std::map<const ir::Node*, std::vector<std::vector<Defect>>> byFunction() {
    std::map<const ir::Node*, std::vector<std::vector<Defect>>> out;
    for (size_t c = 0; c < found_.size(); ++c) {
      for (const bool own : {true, false}) {
        for (Found& f : found_[c]) {
          if (f.own != own)
            continue;
          auto& lists = out[f.function];
          lists.resize(found_.size());
          lists[c].push_back(std::move(f.defect));
        }
      }
    }
    return out;
  }

 private:
  std::vector<std::vector<Found>> found_;
  std::vector<std::map<std::pair<int, int>, size_t>> index_;
};

bool hasBody(const ir::Node& fn) {
  return std::any_of(fn.kids.begin(), fn.kids.end(),
                     [](const ir::Node* k) { return k && k->kind == ir::Node::Kind::Compound; });
}

} // namespace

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

namespace {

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

/// `gets()` is one mistake, too: that it cannot be told the size is why the
/// function is dangerous. The whole-unit checkers' defects are in by now.
void mergeDangerousCall(std::vector<Defect>& defects) {
  for (size_t i = 0; i < defects.size(); ++i) {
    if (defects[i].checker.id != "KGM-SEC-001")
      continue;
    for (Defect& kept : defects) {
      const Defect& gone = defects[i];
      if (kept.checker.id != "KGM-BUF-006" || kept.location.line != gone.location.line ||
          kept.location.column != gone.location.column || kept.location.file != gone.location.file)
        continue;
      for (const int cwe : gone.taxonomy.cwe) {
        if (std::find(kept.taxonomy.cwe.begin(), kept.taxonomy.cwe.end(), cwe) ==
            kept.taxonomy.cwe.end())
          kept.taxonomy.cwe.push_back(cwe);
      }
      kept.notes.insert(kept.notes.end(), gone.notes.begin(), gone.notes.end());
      kept.integrity = std::max(kept.integrity, gone.integrity);
      kept.impact = std::max(kept.impact, gone.impact);
      defects.erase(defects.begin() + i--);
      break;
    }
  }
}

} // namespace

namespace {

DriverResult analyzeHere(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options);

} // namespace

DriverResult runAnalysis(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
                         const DriverOptions& options) {
  // A shallow unit fits on any thread; a deep one asks for its own (T-99).
  if (tu.nesting <= 128)
    return analyzeHere(tu, registry, options);
  DriverResult out;
  core::onDeepStack([&] { out = analyzeHere(tu, registry, options); });
  return out;
}

namespace {

DriverResult analyzeHere(const ir::TranslationUnit& tu, const CheckerRegistry& registry,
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
  // Last, so that the lists of the checkers keep their places.
  std::unique_ptr<FunctionObserver> observer;
  if (options.observer && !hooks.empty()) {
    observer = options.observer();
    hooks.push_back(observer.get());
  }
  engine::RunOptions run;
  run.limits = engine::limitsForLevel(options.level);
  run.tu = &tu;
  run.models = options.models;
  const std::set<const ir::Node*> incomplete = incompleteFunctions(tu, fns);
  std::set<int> nullReturners;
  if (!hooks.empty()) {
    nullReturners = engine::nullReturningFunctions(fns, run);
    run.nullReturners = &nullReturners;
  }
  if (options.budget.steps != 0)
    run.budget = &budget; // an explicit budget bounds everything

  // What the calls of the unit can be followed into (T-88).
  std::unique_ptr<engine::Program> program;
  std::unique_ptr<engine::Members> members;
  if (!hooks.empty()) {
    program = std::make_unique<engine::Program>(tu, fns, incomplete, options.link, options.unit);
    // A pairing sizes a block only where all its writes can have been seen:
    // in a program, read whole (see engine/members.h).
    const bool wholeProgram =
        options.link != nullptr ||
        (incomplete.empty() && std::any_of(fns.begin(), fns.end(), [](const auto* f) {
           return f && f->name == "main" && engine::hasBody(*f);
         }));
    if (wholeProgram) {
      members = std::make_unique<engine::Members>(fns, options.link, options.unit);
      run.members = members.get();
    }
  }

  struct Row {
    const ir::Node* fn = nullptr;
    AnalysisResult result;
    std::vector<std::vector<Defect>> others; ///< parallel to checkers
  };
  std::vector<Row> rows;
  Reports reports(hooks.size());
  for (ir::Node* fn : fns) {
    if (!fn || (fn->isSystemHeader && !options.systemHeaders))
      continue;
    Row row;
    row.fn = fn;
    row.result.function = fn->name;
    row.result.file = fn->loc.file;
    if (!hooks.empty()) {
      if (const auto cfg = midend::buildCfg(fn)) {
        run.incomplete = incomplete.count(fn) != 0;
        run.program = program.get();
        engine::RunResult explored = engine::run(*cfg, *fn, hooks, run);
        if (observer)
          observer->finish(*fn, &explored, run.incomplete);
        bool truncated = explored.truncated;
        if (!explored.contextual) {
          reports.add(fn, std::move(explored), true, true);
        } else if (run.incomplete || explored.conditionsSettled) {
          reports.add(fn, std::move(explored), false, true);
        } else {
          // "On every path" is only said of the function on its own. What that
          // run finds at sinks stands too when the one with calls was cut short,
          // but is not worth a second run by itself.
          run.program = nullptr;
          if (observer) // the first run is the one that is logged
            hooks.pop_back();
          engine::RunResult alone = engine::run(*cfg, *fn, hooks, run);
          if (observer) {
            hooks.push_back(observer.get());
            alone.defects.emplace_back();
            alone.sites.emplace_back();
          }
          const bool partial = explored.truncated;
          truncated = truncated || alone.truncated;
          reports.add(fn, std::move(explored), false, true);
          reports.add(fn, std::move(alone), true, partial);
        }
        row.result.truncated = truncated;
        if (truncated)
          out.truncatedFunctions.push_back(fn->name);
      } else if (observer) {
        observer->finish(*fn, nullptr, incomplete.count(fn) != 0);
      }
    }
    row.others.resize(checkers.size());
    for (size_t c = 0; c < checkers.size(); ++c) {
      if (!checkers[c]->pathHooks())
        row.others[c] = checkers[c]->analyzeFunction(*fn, budget);
    }
    rows.push_back(std::move(row));
    if (budget.exhausted()) {
      out.budgetExhausted = true;
      break; // partial results (spec 02 §7.2)
    }
  }

  // One row per function, its defects in checker order. A sink can lie in a
  // function the budget did not reach, or (a lambda) in none of the list.
  auto found = reports.byFunction();
  const auto take = [&](Row& row) {
    const auto it = found.find(row.fn);
    size_t path = 0;
    for (size_t c = 0; c < checkers.size(); ++c) {
      std::vector<Defect>* from = &row.others[c];
      if (checkers[c]->pathHooks()) {
        from = it == found.end() ? nullptr : &it->second[path];
        ++path;
      }
      if (from) {
        for (Defect& d : *from)
          row.result.defects.push_back(std::move(d));
      }
    }
    if (it != found.end())
      found.erase(it);
    mergeSameCause(row.result.defects);
  };
  const auto finish = [&](Row& row) {
    finishLocations(tu, options, row.result.defects);
    const bool body = hasBody(*row.fn);
    if (body || !row.result.defects.empty())
      out.results.push_back(std::move(row.result));
    if (body)
      ++out.functionsAnalyzed;
  };
  for (Row& row : rows) {
    take(row);
    finish(row);
  }
  for (const ir::Node* fn : fns) {
    if (!fn || !found.count(fn))
      continue;
    Row row;
    row.fn = fn;
    row.result.function = fn->name;
    row.result.file = fn->loc.file;
    row.others.resize(checkers.size());
    take(row);
    finishLocations(tu, options, row.result.defects);
    if (!row.result.defects.empty())
      out.results.push_back(std::move(row.result));
  }
  // What is left is in no listed function: by position in the unit.
  std::vector<std::pair<int, const ir::Node*>> rest;
  for (const auto& [fn, lists] : found)
    rest.emplace_back(fn->id, fn);
  std::sort(rest.begin(), rest.end());
  // T-89: functions of other units, built when a call asked for them.
  std::set<const ir::Node*> imported;
  if (program)
    imported.insert(program->imported().begin(), program->imported().end());
  for (const auto& [id, fn] : rest) {
    Row row;
    row.fn = fn;
    row.result.function = fn->name;
    row.result.file = fn->loc.file;
    row.others.resize(checkers.size());
    take(row);
    finishLocations(tu, options, row.result.defects);
    if (imported.count(fn)) {
      row.result.imported = true;
      for (Defect& d : row.result.defects)
        d.imported = true;
    }
    if (!row.result.defects.empty())
      out.results.push_back(std::move(row.result));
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

  std::vector<ir::Node*> known = fns;
  if (program)
    known.insert(known.end(), program->imported().begin(), program->imported().end());
  Anchorer anchorer(tu, known, options.projectRoot);
  for (AnalysisResult& result : out.results) {
    mergeDangerousCall(result.defects);
    for (Defect& defect : result.defects)
      anchorer.anchor(defect);
  }
  return out;
}

} // namespace

} // namespace kagami::analysis
