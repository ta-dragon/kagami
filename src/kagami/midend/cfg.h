// KAGAMI — CFG builder v0 (Phase 0).
//
// Builds a structured control-flow graph per function from the TU-IR.
// Handles if / while / do-while / for / switch (with fallthrough) /
// break / continue / return / goto / label / calls that never return
// (exit, abort, ...). Gotos are resolved after the build. try/catch is not
// modelled: the IR does not carry it yet.

#pragma once

#include "ir/ir.h"

#include <memory>
#include <string>
#include <vector>

namespace kagami::midend {

struct CfgEdge {
  unsigned target = 0;
  std::string cond; ///< Condition description ("" = unconditional)
  ir::SourceLocation condLoc;
};

struct CfgBlock {
  unsigned id = 0;
  std::string label;            ///< entry/then/else/while.cond/label:<name>/...
  std::vector<ir::Node*> stmts; ///< IR statement nodes, in order
  ir::SourceLocation startLoc;
  std::vector<CfgEdge> succs;
  bool closed = false; ///< Terminated (no fallthrough out)
};

struct Cfg {
  ir::Node* function = nullptr;
  std::vector<CfgBlock> blocks;
  std::vector<std::string> notes;
};

/// Build the CFG of a Function IR node (nullptr body: single closed block).
std::unique_ptr<Cfg> buildCfg(ir::Node* functionDecl);

/// Human-readable dump.
std::string dumpCfgText(const Cfg& cfg);

} // namespace kagami::midend