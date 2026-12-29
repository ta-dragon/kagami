// src/kagami/checkers/taint_values.h — which values input can still give a
// number on the current path, and what the checkers say about tainted data.
//
// path_values claims only what the path has evidence for. For data from outside
// it is the other way round: it may be anything its type allows until a
// condition of the path says otherwise.

#pragma once

#include "engine/path_engine.h"

#include <optional>
#include <string>

namespace kagami::checkers {

/// The values a number can take. A missing side makes no claim.
struct Reach {
  std::optional<long long> lo, hi;
  bool below = false, above = false; ///< past the limits of long long
  bool exact() const { return lo && hi && *lo == *hi && !below && !above; }
  std::string str() const;
};

Reach reachOf(const engine::Context& context, const engine::Value& v);
/// a + b, a - b, a * b.
Reach reachBinary(const std::string& op, const Reach& a, const Reach& b);
/// The value converted to `type`.
Reach reachConverted(const Reach& r, midend::IntType type);

/// Data from outside (not rand()) that the number was computed from.
std::optional<engine::Taint> externalValue(const engine::Context& context, const engine::Value& v);
/// Data from outside in the memory `pointer` leads to.
std::optional<engine::Taint> externalText(const engine::Context& context,
                                          const engine::Value& pointer);

/// "recv()", "argv", "std::cin".
std::string sourceName(const engine::Taint& taint);

/// Fill the fields every report about tainted data has: origin and note.
/// `what` completes "… from recv() (line 12) ".
void describeSource(engine::Context::Report& report, const engine::Taint& taint,
                    const std::string& what);

/// The argument expression `i` of a call, constructor calls included.
const ir::Node* argumentOf(const engine::CallEvent& event, size_t i);

} // namespace kagami::checkers
