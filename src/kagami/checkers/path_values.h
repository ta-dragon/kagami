// src/kagami/checkers/path_values.h — what the current path proves about a
// value and about the memory a pointer refers to.

#pragma once

#include "engine/path_engine.h"

#include <optional>
#include <string>
#include <vector>

namespace kagami::checkers {

/// Bounds the path has evidence for: a constant or a condition. The limits of
/// a type are not evidence, so an unconstrained value has neither side.
struct Bounds {
  std::optional<long long> lo, hi;
  bool exact() const { return lo && hi && *lo == *hi; }
  std::string str() const;
};

Bounds boundsOf(const engine::Context& context, const engine::Value& v);

/// a + b, a - b, a * b on the bounds; a side that would not fit is dropped.
Bounds add(const Bounds& a, const Bounds& b);
Bounds subtract(const Bounds& a, const Bounds& b);
Bounds multiply(const Bounds& a, const Bounds& b);

/// Variables `node` reads, for the event trace.
std::vector<int> declsOf(const ir::Node& node);

/// False when a claim about `value` may rest on a statement the function lost
/// to a compile error: only what involves no variable stays certain.
bool settled(const engine::Context& context, const ir::Node& value);

/// Where a pointer points inside an object of known size.
struct Target {
  Bounds offset;                      ///< bytes from the start of the object
  std::optional<long long> capacity;  ///< largest size in bytes it can have
  std::optional<engine::Value> count; ///< heap block: `count` * `element` bytes
  long long element = 0;              ///< size of one element, 0 when unknown
};

/// `element`: size of what the pointer expression points to (0: unknown).
std::optional<Target> targetOf(const engine::Context& context, const engine::Value& pointer,
                               long long element);

/// One memory access that leaves its object.
struct Overrun {
  enum class Kind {
    Before, ///< BACKWARD_BUFFER_OVERFLOW
    After,  ///< FORWARD_BUFFER_OVERFLOW
    Equal,  ///< OFF_BY_ONE: the index may equal the symbolic size (`i <= n`)
  };
  Kind kind = Kind::After;
  const ir::Node* node = nullptr; ///< the access or the library call
  const ir::Node* cause = nullptr;
  std::string buffer, index; ///< source text
  std::string detail;        ///< for the note
  std::string value;         ///< for the event
  std::vector<int> decls;
};

std::vector<Overrun> overruns(const engine::Context& context, const engine::IndexEvent& event);
std::vector<Overrun> overruns(const engine::Context& context, const engine::DerefEvent& event);
std::vector<Overrun> overruns(const engine::Context& context, const engine::CallEvent& event);

/// Text of an expression as it appears in notes.
std::string textOf(const ir::Node* node);

} // namespace kagami::checkers
