// src/kagami/checkers/data_bounds.h — bounds that rest on what data says
// (T-96): lengths and indexes read from input that nothing limits.

#pragma once

#include "checkers/path_values.h"
#include "engine/buffers.h"
#include "engine/members.h"
#include "ir/ir.h"

#include <optional>
#include <string>

#include <set>

namespace kagami::checkers {

/// `id = read_u32(); if (id >= N) return;` with a signed `id`: half of what can
/// be read passes the test as a negative number.
bool checkedOnlyAbove(const engine::Context& context, const engine::Value& v);

/// The writes `s[i] = read(); ... i++;` of a loop that only ends when the data
/// says so (`if (!s[i]) break;`): nothing in it limits `i`.
bool writtenUntilTheData(const ir::Node& function, const ir::Node& subscript);

/// A copy into a fixed array by a length nothing on the path limits, though
/// the data or the function show that it needs a limit: the length was read
/// from the very data being copied (`memcpy(name, p + 2, p[1])`), or it is
/// tested against the size of the array somewhere else (`n >= 4 || n <= 20`).
/// Returns what to say about it.
std::optional<std::string> unguardedLength(const engine::Context& context, const ir::Node& call,
                                           const engine::Value& length,
                                           const engine::Memory& target,
                                           const std::optional<engine::Memory>& source);

/// T-103: a subscript of an array of fixed size whose index goes up to a
/// member or global with nothing to stop it at the size, and what says so.
struct OpenIndex {
  const ir::Node* subscript = nullptr;
  std::string index, detail;
  bool write = false;
};

std::vector<OpenIndex> openIndexes(const ir::TranslationUnit& tu, const ir::Node& function,
                                   const std::map<int, engine::IndexFact>& facts);

} // namespace kagami::checkers
