// src/kagami/analysis/anchor.h — position-free identity of a defect's sink
// (the fingerprint input), shared by the driver and the path engine.

#pragma once

#include "ir/ir.h"

#include <set>
#include <string>

namespace kagami::analysis {

/// Anonymous type spellings embed "at <path>:<line>:<col>"; drop the position.
std::string withoutPositions(const std::string& s);

/// Structural text of `sink` plus the variables `target` (the enclosing
/// declaration or assignment, or null) computes.
std::string sinkAnchorOf(const ir::Node& sink, const ir::Node* target);

/// Names the sink and its target mention.
std::set<std::string> sinkSymbols(const ir::Node& sink, const ir::Node* target);

} // namespace kagami::analysis
