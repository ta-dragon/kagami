// KAGAMI — fuzz mutator implementation.

#include "fuzz_mutate.h"

#include <algorithm>
#include <cctype>
#include <utility>
#include <vector>

namespace kagami::fuzz {
namespace {

const char kPunct[] = "{}[]();*+-/<>&|!?~='%\" \t\n0123456789abcdefgx";

const std::vector<std::string> kOps = {"+",  "-",  "*", "/", "%",  "&",  "|",  "^",  "<<", ">>",
                                       "==", "!=", "<", ">", "<=", ">=", "&&", "||", "!=", "!"};
const std::vector<std::string> kIdPool = {"x",  "y",  "n",  "i",  "v",  "g0",  "f0",
                                          "p0", "m0", "S0", "T0", "E0", "tmp", "val"};

int ri(std::mt19937_64& rng, int n) {
  if (n <= 1)
    return 0;
  return static_cast<int>(std::uniform_int_distribution<int>(0, n - 1)(rng));
}

/// All identifier-ish spans in `s`.
std::vector<std::pair<size_t, size_t>> collectIdents(const std::string& s) {
  std::vector<std::pair<size_t, size_t>> out;
  size_t i = 0;
  while (i < s.size()) {
    if (std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_') {
      size_t j = i;
      while (j < s.size() && (std::isalnum(static_cast<unsigned char>(s[j])) || s[j] == '_'))
        ++j;
      out.push_back({i, j - i});
      i = j;
    } else {
      ++i;
    }
  }
  return out;
}

void opByteFlip(std::string& s, std::mt19937_64& rng) {
  if (s.empty())
    return;
  size_t p = ri(rng, static_cast<int>(s.size()));
  s[p] = static_cast<char>(s[p] ^ (1u << ri(rng, 8)));
}

void opByteReplace(std::string& s, std::mt19937_64& rng) {
  if (s.empty())
    return;
  size_t p = ri(rng, static_cast<int>(s.size()));
  s[p] = kPunct[ri(rng, static_cast<int>(sizeof(kPunct)) - 1)];
}

void opInsertPunct(std::string& s, std::mt19937_64& rng) {
  if (s.empty())
    return;
  size_t p = ri(rng, static_cast<int>(s.size()));
  s.insert(p, 1, kPunct[ri(rng, static_cast<int>(sizeof(kPunct)) - 1)]);
}

void opDeleteRange(std::string& s, std::mt19937_64& rng) {
  if (s.empty())
    return;
  size_t p = ri(rng, static_cast<int>(s.size()));
  size_t n = 1 + ri(rng, 64);
  s.erase(p, std::min(n, s.size() - p));
}

void opDuplicateRange(std::string& s, std::mt19937_64& rng) {
  if (s.empty())
    return;
  size_t p = ri(rng, static_cast<int>(s.size()));
  size_t n = std::min<size_t>(1 + ri(rng, 256), s.size() - p);
  s.insert(p, s.substr(p, n));
}

void opSwapLines(std::string& s, std::mt19937_64& rng) {
  // Find line start offsets.
  std::vector<size_t> starts{0};
  for (size_t i = 0; i < s.size(); ++i)
    if (s[i] == '\n' && i + 1 < s.size())
      starts.push_back(i + 1);
  if (starts.size() < 2)
    return;
  size_t a = ri(rng, static_cast<int>(starts.size() - 1));
  size_t b = ri(rng, static_cast<int>(starts.size() - 1));
  if (a == b)
    return;
  if (a > b)
    std::swap(a, b);
  size_t endA = starts[a + 1];
  size_t endB = (b + 1 < starts.size()) ? starts[b + 1] : s.size();
  std::string la = s.substr(starts[a], endA - starts[a]);
  std::string lb = s.substr(starts[b], endB - starts[b]);
  s.replace(starts[a], endB - starts[a], lb + la);
}

void opDuplicateLine(std::string& s, std::mt19937_64& rng) {
  size_t nl = s.rfind('\n');
  if (nl == std::string::npos)
    return;
  size_t start = nl + 1;
  size_t end = s.find('\n', start);
  if (end == std::string::npos)
    end = s.size();
  s.insert(end, "\n" + s.substr(start, end - start));
}

void opIdentReplace(std::string& s, std::mt19937_64& rng) {
  auto idents = collectIdents(s);
  if (idents.empty())
    return;
  auto [off, len] = idents[ri(rng, static_cast<int>(idents.size()))];
  int roll = ri(rng, 100);
  if (roll < 60) {
    s.replace(off, len, kIdPool[ri(rng, static_cast<int>(kIdPool.size()))]);
  } else if (roll < 80) {
    s.erase(off, len);
  } else {
    s.insert(off, kIdPool[ri(rng, static_cast<int>(kIdPool.size()))]);
  }
}

void opOpReplace(std::string& s, std::mt19937_64& rng) {
  const std::string& op = kOps[ri(rng, static_cast<int>(kOps.size()))];
  size_t best = std::string::npos;
  size_t from = 0;
  while (from < s.size()) {
    size_t p = s.find(op, from);
    if (p == std::string::npos)
      break;
    best = p;
    from = p + 1;
    if (ri(rng, 4) == 0)
      break; // reservoir-ish: stop early sometimes
  }
  if (best == std::string::npos)
    return;
  const std::string& repl = kOps[ri(rng, static_cast<int>(kOps.size()))];
  s.replace(best, op.size(), repl);
}

} // namespace

std::string mutate(const std::string& src, std::mt19937_64& rng, int strength) {
  std::string s = src;
  if (s.empty())
    return s;
  for (int i = 0; i < strength && !s.empty(); ++i) {
    switch (ri(rng, 9)) {
    case 0:
      opByteFlip(s, rng);
      break;
    case 1:
      opByteReplace(s, rng);
      break;
    case 2:
      opInsertPunct(s, rng);
      break;
    case 3:
      opDeleteRange(s, rng);
      break;
    case 4:
      opDuplicateRange(s, rng);
      break;
    case 5:
      opSwapLines(s, rng);
      break;
    case 6:
      opDuplicateLine(s, rng);
      break;
    case 7:
      opIdentReplace(s, rng);
      break;
    default:
      opOpReplace(s, rng);
      break;
    }
  }
  return s;
}

std::string splice(const std::string& a, const std::string& b, std::mt19937_64& rng) {
  if (a.empty() || b.empty())
    return a.empty() ? b : a;
  // Cut at a line boundary near the middle of each.
  size_t ma = a.size() / 2;
  size_t pa = a.find('\n', ma);
  if (pa == std::string::npos)
    pa = a.size();
  else
    pa += 1;
  size_t mb = b.size() / 2;
  size_t pb = b.find('\n', mb);
  if (pb == std::string::npos)
    pb = b.size();
  else
    pb += 1;
  (void)rng;
  return a.substr(0, pa) + b.substr(pb);
}

} // namespace kagami::fuzz