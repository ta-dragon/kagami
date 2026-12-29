// KAGAMI — CFG builder v0 (Phase 0).
//
// Builds a structured control-flow graph per function from the TU-IR.
// Handles if / while / do-while / for / range-for / switch (with fallthrough)
// / break / continue / return / goto / label / try / catch / throw / calls
// that never return (exit, abort, noreturn declarations). Gotos are resolved
// after the build.
//
// Exceptions: inside a try, a statement that may throw (call, throw, new)
// starts its own block ("try.stmt"), and the block BEFORE it gets an
// "exception" edge to each handler, so a handler sees the earlier state.
// Exception edges come after the normal ones (first edge = true branch).
// Without a catch(...) they also reach the next enclosing try. A try with
// nothing visible that throws keeps one edge from its entry to each handler.
//
// Loops whose condition is a literal have no impossible edge: a true literal
// has no "exit" edge, do-while(false) has no back edge.

#pragma once

#include "ir/ir.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace kagami::midend {

/// What taking an edge says about the block's condition.
enum class EdgeKind { Plain, True, False, Case, Default, Exception };

struct CfgEdge {
  unsigned target = 0;
  std::string cond; ///< Condition description ("" = unconditional)
  ir::SourceLocation condLoc;
  EdgeKind kind = EdgeKind::Plain;
  const ir::Node* caseStmt = nullptr; ///< Case: the case label
};

struct CfgBlock {
  unsigned id = 0;
  std::string label;            ///< entry/then/else/while.cond/label:<name>/...
  std::vector<ir::Node*> stmts; ///< IR statement nodes, in order
  ir::SourceLocation startLoc;
  std::vector<CfgEdge> succs;
  bool closed = false; ///< Terminated (no fallthrough out)
  /// Controlling expression evaluated at the end of this block (the switch
  /// selector for a switch) and the statement it belongs to.
  ir::Node* cond = nullptr;
  ir::Node* branch = nullptr;
};

struct Cfg {
  ir::Node* function = nullptr;
  std::vector<CfgBlock> blocks;
  std::vector<std::string> notes;
  /// Block that runs off the end of the body (it may itself be unreachable).
  std::optional<unsigned> fallthroughExit;
};

/// Build the CFG of a Function IR node (nullptr body: single closed block).
std::unique_ptr<Cfg> buildCfg(ir::Node* functionDecl);

/// Flag same-TU functions that can never return (every path ends in a
/// noreturn call, a throw or an endless loop) and the DeclRefs naming them.
/// Member calls are left alone: they may dispatch virtually.
void inferNoReturn(const ir::TranslationUnit& tu);

/// Human-readable dump.
std::string dumpCfgText(const Cfg& cfg);

} // namespace kagami::midend