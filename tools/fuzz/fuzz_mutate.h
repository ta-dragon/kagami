// KAGAMI — fuzz mutators (byte / line / token level) and splicing.

#pragma once

#include <random>
#include <string>

namespace kagami::fuzz {

/// Apply `strength` random mutations to `src`.
std::string mutate(const std::string& src, std::mt19937_64& rng, int strength);

/// Concatenate the first half of `a` with the second half of `b`
/// (cut at line boundaries).
std::string splice(const std::string& a, const std::string& b, std::mt19937_64& rng);

} // namespace kagami::fuzz