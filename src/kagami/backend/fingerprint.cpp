// src/kagami/backend/fingerprint.cpp — Backend.Fingerprint (T-50).

#include "backend/fingerprint.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <regex>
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

/// Length-prefixed field: <decimal-size>:<bytes>;. Prevents delimiter
/// collisions between checker/function/event fields.
void appendField(std::string& out, const std::string& field) {
  out += std::to_string(field.size());
  out += ':';
  out += field;
  out += ';';
}

/// Heap/resource tokens ("heap2", "res1") are internal numbering.
std::string withoutNumbering(const std::string& value) {
  static const std::regex pattern("\\b(heap|res)[0-9]+\\b");
  return std::regex_replace(value, pattern, "$1");
}

std::string slashes(std::string path) {
  std::replace(path.begin(), path.end(), '\\', '/');
  return path;
}

std::string canonicalInput(const analysis::Defect& defect) {
  std::string out;
  appendField(out, "kagami-fp/" + std::to_string(kFingerprintScheme));
  appendField(out, defect.checker.id);
  appendField(
      out, slashes(defect.definitionFile.empty() ? defect.location.file : defect.definitionFile));
  appendField(out, defect.functionSignature.empty() ? defect.function : defect.functionSignature);
  appendField(out, defect.sinkAnchor);
  for (const analysis::DefectEvent& event : defect.events) {
    // Dead-code events name CFG blocks (internal numbering) and count
    // statements; the sink anchor already identifies the dead statement.
    const bool dead = event.kind == "dead";
    appendField(out, "event");
    appendField(out, event.kind);
    appendField(out, dead ? "" : withoutNumbering(event.symbol));
    appendField(out, dead ? "" : withoutNumbering(event.value));
    appendField(out, event.condition);
    appendField(out, event.hasTaken ? (event.taken ? "1" : "0") : "-");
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

void assignFingerprints(std::vector<analysis::AnalysisResult>& results) {
  std::map<std::string, std::vector<analysis::Defect*>> groups;
  for (analysis::AnalysisResult& result : results) {
    for (analysis::Defect& defect : result.defects)
      groups[canonicalInput(defect)].push_back(&defect);
  }
  for (auto& [input, group] : groups) {
    // Order inside an otherwise identical group: source position, never the
    // order in which the workers delivered the defects.
    std::stable_sort(group.begin(), group.end(),
                     [](const analysis::Defect* a, const analysis::Defect* b) {
                       return std::tie(a->location.file, a->location.line, a->location.column) <
                              std::tie(b->location.file, b->location.line, b->location.column);
                     });
    for (size_t i = 0; i < group.size(); ++i) {
      std::string keyed = input;
      if (i > 0) { // the first one keeps fingerprintOf(), so adding a twin is stable
        appendField(keyed, "occurrence");
        appendField(keyed, std::to_string(i));
      }
      group[i]->fingerprint = sha1Hex(keyed);
      if (group[i]->id.empty())
        group[i]->id = "df-" + group[i]->fingerprint.substr(0, 16);
    }
  }
}

} // namespace kagami::backend
