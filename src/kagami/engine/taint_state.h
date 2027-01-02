// src/kagami/engine/taint_state.h — what one path knows about data that came
// from outside the program (docs/spec/02 and 03 §3).
//
// Two things can be tainted: a value (a symbol: the number atoi() returned)
// and the contents of memory (the buffer fgets() filled, the string getenv()
// points to). Expressions computed from a tainted symbol are tainted without
// an entry of their own.

#pragma once

#include <cstdint>

namespace kagami::ir {
struct Node;
}

namespace kagami::engine {

struct Taint {
  static constexpr std::uint16_t kExternal = 1; ///< attacker data; without it: rand()
  // What conditions of the path have said about it.
  static constexpr std::uint16_t kLow = 2;     ///< compared with a lower bound
  static constexpr std::uint16_t kHigh = 4;    ///< compared with an upper bound
  static constexpr std::uint16_t kZero = 8;    ///< compared with zero
  static constexpr std::uint16_t kText = 16;   ///< the characters were examined
  static constexpr std::uint16_t kLength = 32; ///< the length was examined
  // What the value is.
  static constexpr std::uint16_t kByte = 64;       ///< getchar(): -1 .. 255
  static constexpr std::uint16_t kCharacter = 128; ///< one character of a text
  static constexpr std::uint16_t kFirst = 256;     ///< the first character of a text
  static constexpr std::uint16_t kRandom = 512;    ///< rand(): 0 .. maximum
  /// Input by what the code looks like (a reader's name, bytes put together),
  /// not by a library that is known: evidence for where a number goes, not for
  /// what arithmetic may do with it.
  static constexpr std::uint16_t kGuessed = 1024;
  static constexpr std::uint16_t kChecks = kLow | kHigh | kZero | kText | kLength;

  const ir::Node* source = nullptr; ///< where it entered the program
  std::uint16_t flags = 0;
  std::uint32_t maxLength = 0; ///< longest text in characters; 0: no limit
  std::uint32_t from = 0;      ///< region: the text a character was read from
  std::uint32_t alias = 0;     ///< symbol: abs(x), toupper(c): checks reach x
  std::uint8_t bits = 0;       ///< unsigned and no wider than this; 0: its type's

  bool has(std::uint16_t f) const { return (flags & f) != 0; }
  bool external() const { return has(kExternal); }

  friend bool operator==(const Taint&, const Taint&) = default;
};

/// What two tainted inputs make together: checked only if both were.
inline Taint mergeTaint(const Taint& a, const Taint& b) {
  Taint out = a.external() || !b.external() ? a : b;
  const std::uint16_t checks = a.flags & b.flags & Taint::kChecks;
  out.flags = static_cast<std::uint16_t>((out.flags & ~Taint::kChecks) | checks);
  if ((a.flags | b.flags) & Taint::kExternal)
    out.flags |= Taint::kExternal;
  if ((a.external() && !a.has(Taint::kGuessed)) || (b.external() && !b.has(Taint::kGuessed)))
    out.flags &= static_cast<std::uint16_t>(~Taint::kGuessed);
  out.bits = !a.bits || !b.bits ? 0 : a.bits > b.bits ? a.bits : b.bits;
  out.maxLength = !a.maxLength || !b.maxLength ? 0
                  : a.maxLength > b.maxLength  ? a.maxLength
                                               : b.maxLength;
  return out;
}

} // namespace kagami::engine
