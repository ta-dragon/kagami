// src/kagami/checkers/path_values.h — what the current path proves about a
// value (engine/bounds.h) and helpers for notes. Memory accesses are judged in
// checkers/buffer_access.h.

#pragma once

#include "engine/bounds.h"

#include <optional>
#include <string>
#include <vector>

namespace kagami::checkers {

using engine::add;
using engine::Bounds;
using engine::boundsOf;
using engine::multiply;
using engine::subtract;

/// Variables `node` reads, for the event trace.
std::vector<int> declsOf(const ir::Node& node);

/// False when a claim about `value` may rest on a statement the function lost
/// to a compile error: only what involves no variable stays certain.
bool settled(const engine::Context& context, const ir::Node& value);

/// Text of an expression as it appears in notes.
std::string textOf(const ir::Node* node);

} // namespace kagami::checkers
