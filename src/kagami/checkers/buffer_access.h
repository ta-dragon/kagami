// src/kagami/checkers/buffer_access.h — memory accesses that leave their
// object (T-90): subscripts, dereferences and library calls, on the sizes and
// string lengths of engine/buffers.h.
//
// Each event gives at most one finding, and each finding belongs to exactly
// one checker, so one defect is reported once.

#pragma once

#include "engine/buffers.h"

#include <optional>
#include <string>
#include <vector>

namespace kagami::checkers {

class PathChecker;

/// One pointer a call or an access uses: where it points and how far it goes.
/// Also the hook for other checkers (T-91): `start` and `length` in bytes
/// against `memory.size`.
struct BufferAccess {
  const ir::Node* node = nullptr;    ///< subscript, dereference or call
  const ir::Node* pointer = nullptr; ///< the pointer expression
  engine::Memory memory;
  engine::Bounds start, length;
  std::optional<engine::Linear> at, bytes; ///< the same as linear terms
  /// Amount the access grows with, when it is one value: the index or count.
  engine::Value amount;
  bool write = false;
  bool library = false; ///< made by a library function
};

/// The accesses of an event, without judging them.
std::vector<BufferAccess> accessesOf(const engine::Context& context,
                                     const engine::IndexEvent& event);
std::vector<BufferAccess> accessesOf(const engine::Context& context,
                                     const engine::DerefEvent& event);
std::vector<BufferAccess> accessesOf(const engine::Context& context,
                                     const engine::CallEvent& event);

struct BufferFinding {
  enum class Kind {
    Before,       ///< BACKWARD_BUFFER_OVERFLOW
    After,        ///< FORWARD_BUFFER_OVERFLOW
    Equal,        ///< OFF_BY_ONE: the index may equal the symbolic size
    SizeArgument, ///< BUFFER_SIZE_MISMATCH
    NoTerminator, ///< MISSING_NUL_TERMINATION
    Unbounded,    ///< STR_FUNC_MISUSE
    AllocSize,    ///< ALLOC_SIZE_MISMATCH
  };
  Kind kind = Kind::After;
  const ir::Node* node = nullptr; ///< where it is reported
  const ir::Node* cause = nullptr;
  const ir::Node* eventAt = nullptr; ///< the access, when `node` is the allocation
  std::string buffer, index;         ///< source text
  std::string detail;                ///< for the note
  std::string value;                 ///< for the event
  std::vector<int> decls;
  std::vector<int> cwe;
  int integrity = 0; ///< 0: the checker's own
};

std::optional<BufferFinding> bufferFinding(const engine::Context& context,
                                           const engine::IndexEvent& event);
std::optional<BufferFinding> bufferFinding(const engine::Context& context,
                                           const engine::DerefEvent& event);
std::optional<BufferFinding> bufferFinding(const engine::Context& context,
                                           const engine::CallEvent& event);

/// Report `finding` with `base` (the checker's own taxonomy is replaced by the
/// CWE of the finding) under the event kind `eventKind`.
void reportBufferFinding(engine::Context& context, const BufferFinding& finding,
                         analysis::Defect base, const char* eventKind);

} // namespace kagami::checkers
