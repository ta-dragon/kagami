// src/kagami/engine/buffers.h — how much memory is valid from a pointer and
// where the terminator of a string is (T-90).
//
// Everything counts in bytes. A size or a position is known as bounds (what a
// constant or a condition showed) and, when it depends on one unknown value,
// as a linear term of it: `malloc(n)` followed by `p[n] = 0` is then as
// certain as `malloc(8)` followed by `p[8] = 0`.

#pragma once

#include "engine/bounds.h"

#include <optional>
#include <string>
#include <vector>

namespace kagami::engine {

/// A type whose elements make a string: char, wchar_t, char16_t, char32_t.
bool isCharacter(const ir::Type* t);

/// scale * sym + add; a constant has sym 0 and scale 0.
struct Linear {
  SymId sym = 0;
  long long scale = 0, add = 0;
  static Linear constant(long long c) { return {0, 0, c}; }
  bool isConstant() const { return sym == 0; }
};

std::optional<Linear> linearOf(const Context& context, const Value& v);
/// nullopt when the result has two unknowns or does not fit.
std::optional<Linear> plus(const std::optional<Linear>& a, const std::optional<Linear>& b);
std::optional<Linear> times(const std::optional<Linear>& a, const std::optional<Linear>& b);
/// a - b, when both depend on the unknown in the same way.
std::optional<long long> difference(const std::optional<Linear>& a, const std::optional<Linear>& b);

enum class Storage { Unknown, Stack, Heap, Static };

/// Where a pointer points: the object, the position in it and its size.
struct Memory {
  RegionId object = 0; ///< array, block, variable or string literal (0: unknown)
  Storage storage = Storage::Unknown;
  bool sized = false; ///< the start and the size of the object are known
  Bounds offset;      ///< bytes from the start of the object to the pointer
  std::optional<Linear> at = Linear::constant(0); ///< the same as a term
  Bounds size;                                    ///< bytes of the object
  std::optional<Linear> bytes;                    ///< the same as a term
  long long element = 0;                          ///< size of its elements
  bool member = false;                            ///< a member: pointing before it may be meant
  bool overlapped = false;                        ///< in a union: its size bounds no library call
  bool computed = false;                          ///< reached by pointer arithmetic
  const ir::Node* allocation = nullptr;           ///< heap block: where it was made
  const std::string* from = nullptr;              ///< why it is taken to have this size
};

/// How many bytes past the end an access of `length` bytes at `at` can reach in
/// an object of `size` bytes, when the two depend on different unknowns and the
/// comparisons of the path bound one by the other (`i < n` with `b[i + 1]`).
std::optional<long long> pastByOrder(const Context& context, const Linear& at, long long length,
                                     const Linear& size);

/// The size was computed from a number in a narrower type, which need not hold
/// it (`uint16_t count = number * 2`), and the index at `at` is bounded by that
/// number itself, not by what is left of it.
bool narrowedBelow(const Context& context, const Linear& at, const Linear& size);

/// `stride`: size of what the pointer expression points to (0: unknown).
std::optional<Memory> memoryAt(const Context& context, const Value& pointer, long long stride = 0);

/// The same for a sub-array taken out of an array of arrays: a library call
/// may run over the rows.
Memory wholeArray(const Context& context, Memory m);

/// The string that starts at a position, in characters of `width` bytes.
struct Length {
  Bounds chars; ///< without the terminator
  std::optional<Linear> exact;
  Value symbol;              ///< the value strlen gave before (Sym 0: none)
  bool unterminated = false; ///< no NUL before the object ends
};

Length lengthAt(const Context& context, const Memory& m, long long width);

/// What a string literal holds.
StringFact literalFact(const ir::Node& literal);

/// The characters of a literal up to its first NUL (escapes count as one).
std::optional<std::string> literalText(const ir::Node& literal);

/// Length of the output of a printf-style call.
struct Formatted {
  Bounds chars;                ///< without the terminator
  std::vector<size_t> strings; ///< arguments read to their terminator
};

/// `format`: index of the format argument; the values follow it.
std::optional<Formatted> formatted(const Context& context, const std::vector<Value>& args,
                                   size_t format);

} // namespace kagami::engine
