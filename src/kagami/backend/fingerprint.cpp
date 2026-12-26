// src/kagami/backend/fingerprint.cpp — Backend.Fingerprint (T-50).

#include "backend/fingerprint.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

namespace kagami::backend {

namespace {

uint32_t rotateLeft(uint32_t value, unsigned amount) {
  return (value << amount) | (value >> (32 - amount));
}

void processBlock(const uint8_t* block, uint32_t state[5]) {
  uint32_t w[80];
  for (int i = 0; i < 16; ++i) {
    const uint8_t* p = block + i * 4;
    w[i] = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
  }
  for (int i = 16; i < 80; ++i) {
    w[i] = rotateLeft(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  }

  uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
  for (int i = 0; i < 80; ++i) {
    uint32_t f, k;
    if (i < 20) {
      f = (b & c) | ((~b) & d);
      k = 0x5a827999;
    } else if (i < 40) {
      f = b ^ c ^ d;
      k = 0x6ed9eba1;
    } else if (i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8f1bbcdc;
    } else {
      f = b ^ c ^ d;
      k = 0xca62c1d6;
    }
    const uint32_t temp = rotateLeft(a, 5) + f + e + k + w[i];
    e = d;
    d = c;
    c = rotateLeft(b, 30);
    b = a;
    a = temp;
  }
  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
}

struct NormalizedEvent {
  std::string kind;
  std::string symbol;
  std::string value;
  std::string condition;
  bool hasTaken = false;
  bool taken = false;
};

bool normalizedLess(const NormalizedEvent& a, const NormalizedEvent& b) {
  return std::tie(a.kind, a.symbol, a.value, a.condition, a.hasTaken, a.taken) <
         std::tie(b.kind, b.symbol, b.value, b.condition, b.hasTaken, b.taken);
}

/// Length-prefixed field: <decimal-size>:<bytes>;. Prevents delimiter
/// collisions between checker/function/event fields.
void appendField(std::string& out, const std::string& field) {
  out += std::to_string(field.size());
  out += ':';
  out += field;
  out += ';';
}

std::string canonicalInput(const analysis::Defect& defect) {
  std::string out;
  appendField(out, "checker");
  appendField(out, defect.checker.id);
  appendField(out, "function");
  appendField(out, defect.function);

  std::vector<NormalizedEvent> events;
  for (const analysis::DefectEvent& event : defect.events) {
    NormalizedEvent normalized;
    normalized.kind = event.kind;
    normalized.symbol = event.symbol;
    normalized.value = event.value;
    normalized.condition = event.condition;
    normalized.hasTaken = event.hasTaken;
    normalized.taken = event.taken;
    events.push_back(std::move(normalized));
  }
  std::sort(events.begin(), events.end(), normalizedLess);
  for (const NormalizedEvent& event : events) {
    appendField(out, "event");
    appendField(out, "kind");
    appendField(out, event.kind);
    appendField(out, "symbol");
    appendField(out, event.symbol);
    appendField(out, "value");
    appendField(out, event.value);
    appendField(out, "condition");
    appendField(out, event.condition);
    appendField(out, "hasTaken");
    appendField(out, event.hasTaken ? "1" : "0");
    appendField(out, "taken");
    appendField(out, event.taken ? "1" : "0");
  }
  return out;
}

} // namespace

std::string sha1Hex(const std::string& data) {
  std::vector<uint8_t> message(data.begin(), data.end());
  const uint64_t bitLength = static_cast<uint64_t>(data.size()) * 8;
  message.push_back(0x80);
  while ((message.size() % 64) != 56)
    message.push_back(0);
  for (int i = 7; i >= 0; --i)
    message.push_back(static_cast<uint8_t>(bitLength >> (i * 8)));

  uint32_t state[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
  for (size_t offset = 0; offset < message.size(); offset += 64)
    processBlock(message.data() + offset, state);

  std::array<uint8_t, 20> digest{};
  for (size_t i = 0; i < 5; ++i) {
    digest[i * 4] = static_cast<uint8_t>(state[i] >> 24);
    digest[i * 4 + 1] = static_cast<uint8_t>(state[i] >> 16);
    digest[i * 4 + 2] = static_cast<uint8_t>(state[i] >> 8);
    digest[i * 4 + 3] = static_cast<uint8_t>(state[i]);
  }
  static const char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(40);
  for (uint8_t byte : digest) {
    out += hex[(byte >> 4) & 0xf];
    out += hex[byte & 0xf];
  }
  return out;
}

std::string fingerprintOf(const analysis::Defect& defect) {
  return sha1Hex(canonicalInput(defect));
}

void computeFingerprint(analysis::Defect& defect) { defect.fingerprint = fingerprintOf(defect); }

} // namespace kagami::backend
