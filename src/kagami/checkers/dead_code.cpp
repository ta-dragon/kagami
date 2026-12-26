// src/kagami/checkers/dead_code.cpp — KGM-LOG-001 implementation.

#include "checkers/dead_code.h"

#include <string>
#include <vector>

#include "midend/cfg.h"
#include "midend/reach.h"

namespace kagami::checkers {

namespace {

using namespace kagami::analysis;

struct Ctx {
  std::vector<Defect> defects;
  std::vector<DefectEvent> events;
  int seq = 0;
  const ir::Node* fn = nullptr;
};

DefectEvent makeEvent(Ctx& ctx, const std::string& kind, const std::string& symbol,
                      const std::string& value, const ir::SourceLocation& loc) {
  DefectEvent e;
  e.seq = ctx.seq++;
  e.kind = kind;
  e.symbol = symbol;
  e.value = value;
  e.hasTaken = false;
  e.taken = false;
  e.loc.file = loc.file;
  e.loc.line = static_cast<int>(loc.line);
  e.loc.column = static_cast<int>(loc.col);
  return e;
}

} // namespace

DeadCodeChecker::DeadCodeChecker() {
  meta_.id = "KGM-LOG-001";
  meta_.name = "DEAD_CODE";
  meta_.kind = CheckerKind::Defect;
  meta_.category = "log";
  meta_.engine = EngineKind::Dataflow;
  meta_.integrity = 3;
  meta_.impact = Impact::Low;
  meta_.defaultEnabled = true;
}

std::vector<Defect> DeadCodeChecker::analyzeFunction(const ir::Node& fn,
                                                     AnalysisBudget& /*budget*/) {
  Ctx ctx;
  ctx.fn = &fn;

  auto cfg = midend::buildCfg(const_cast<ir::Node*>(&fn));
  if (!cfg)
    return {};
  auto reach = midend::buildReachability(*cfg);

  for (unsigned id : reach.unreachable) {
    if (id >= cfg->blocks.size())
      continue;
    const midend::CfgBlock& b = cfg->blocks[id];
    if (b.stmts.empty())
      continue; // empty merge block: nothing to report
    // "dead" event per unreachable block.
    ctx.events.push_back(
        makeEvent(ctx, "dead", b.label, std::to_string(b.stmts.size()), b.startLoc));
    Defect d;
    d.checker.id = "KGM-LOG-001";
    d.checker.name = "DEAD_CODE";
    d.taxonomy.cwe = {561};
    d.integrity = 3; // CFG reachability proof
    d.impact = Impact::Low;
    d.location.file = b.startLoc.file;
    d.location.line = static_cast<int>(b.startLoc.line);
    d.location.column = static_cast<int>(b.startLoc.col);
    d.function = ctx.fn->name;
    d.notes.push_back("unreachable block '" + b.label + "' (" + std::to_string(b.stmts.size()) +
                      " statement(s))");
    ctx.defects.push_back(std::move(d));
  }

  for (Defect& d : ctx.defects)
    d.events = ctx.events;
  return ctx.defects;
}

} // namespace kagami::checkers