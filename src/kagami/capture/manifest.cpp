// src/kagami/capture/manifest.cpp — Capture.Manifest (T-47).

#include "capture/manifest.h"

#include "core/path.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>

namespace kagami::capture {

namespace {

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos)
    return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

size_t skipSpace(const std::string& s, size_t pos) {
  while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos])))
    ++pos;
  return pos;
}

int hexValue(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

/// Parse a JSON string at pos (after optional whitespace). Supports the
/// escapes emitted by jsonEscape below.
std::optional<std::string> parseJsonString(const std::string& s, size_t& pos) {
  pos = skipSpace(s, pos);
  if (pos >= s.size() || s[pos] != '"')
    return std::nullopt;
  ++pos;
  std::string out;
  while (pos < s.size()) {
    char c = s[pos++];
    if (c == '"')
      return out;
    if (c != '\\') {
      out += c;
      continue;
    }
    if (pos >= s.size())
      return std::nullopt;
    char escaped = s[pos++];
    switch (escaped) {
    case '"':
      out += '"';
      break;
    case '\\':
      out += '\\';
      break;
    case '/':
      out += '/';
      break;
    case 'n':
      out += '\n';
      break;
    case 'r':
      out += '\r';
      break;
    case 't':
      out += '\t';
      break;
    case 'b':
      out += '\b';
      break;
    case 'f':
      out += '\f';
      break;
    case 'u': {
      if (pos + 4 > s.size())
        return std::nullopt;
      unsigned value = 0;
      for (int i = 0; i < 4; ++i) {
        int h = hexValue(s[pos + i]);
        if (h < 0)
          return std::nullopt;
        value = value * 16 + static_cast<unsigned>(h);
      }
      pos += 4;
      // v0 manifests are path/command strings; preserve ASCII directly.
      out += value <= 0x7f ? static_cast<char>(value) : '?';
      break;
    }
    default:
      out += escaped;
      break;
    }
  }
  return std::nullopt;
}

/// String value for an exact key. Missing keys yield an engaged empty
/// string (unknown/missing fields are ignored); malformed values are
/// nullopt.
std::optional<std::string> stringValue(const std::string& obj, const std::string& key) {
  size_t pos = obj.find(key);
  if (pos == std::string::npos)
    return std::string();
  pos += key.size();
  size_t colon = obj.find(':', pos);
  if (colon == std::string::npos)
    return std::nullopt;
  pos = colon + 1;
  return parseJsonString(obj, pos);
}

/// Parse a string array value. Missing keys produce an empty array;
/// malformed arrays set malformed=true.
bool stringArrayValue(const std::string& obj, const std::string& key, std::vector<std::string>& out,
                      bool& malformed) {
  out.clear();
  malformed = false;
  size_t pos = obj.find(key);
  if (pos == std::string::npos)
    return true; // absent array: v0 default
  pos += key.size();
  size_t colon = obj.find(':', pos);
  if (colon == std::string::npos) {
    malformed = true;
    return false;
  }
  pos = skipSpace(obj, colon + 1);
  if (pos >= obj.size() || obj[pos] != '[') {
    malformed = true;
    return false;
  }
  ++pos;
  while (pos < obj.size()) {
    pos = skipSpace(obj, pos);
    while (pos < obj.size() && obj[pos] == ',') {
      ++pos;
      pos = skipSpace(obj, pos);
    }
    if (pos < obj.size() && obj[pos] == ']')
      return true;
    if (pos >= obj.size() || obj[pos] != '"') {
      malformed = true;
      return false;
    }
    auto part = parseJsonString(obj, pos);
    if (!part) {
      malformed = true;
      return false;
    }
    out.push_back(*part);
    pos = skipSpace(obj, pos);
    if (pos < obj.size() && obj[pos] == ',') {
      ++pos;
      continue;
    }
    if (pos < obj.size() && obj[pos] == ']')
      return true;
    malformed = true;
    return false;
  }
  malformed = true;
  return false;
}

/// Parse a boolean value; absent keys leave value=false.
bool boolValue(const std::string& obj, const std::string& key, bool& value, bool& malformed) {
  value = false;
  malformed = false;
  size_t pos = obj.find(key);
  if (pos == std::string::npos)
    return true;
  pos += key.size();
  size_t colon = obj.find(':', pos);
  if (colon == std::string::npos) {
    malformed = true;
    return false;
  }
  pos = skipSpace(obj, colon + 1);
  if (obj.compare(pos, 4, "true") == 0) {
    value = true;
    return true;
  }
  if (obj.compare(pos, 5, "false") == 0)
    return true;
  malformed = true;
  return false;
}

/// Find the matching close delimiter, ignoring delimiters in strings.
size_t findMatching(const std::string& s, size_t open, char openChar, char closeChar) {
  int depth = 0;
  bool inString = false, escaped = false;
  for (size_t i = open; i < s.size(); ++i) {
    char c = s[i];
    if (inString) {
      if (escaped)
        escaped = false;
      else if (c == '\\')
        escaped = true;
      else if (c == '"')
        inString = false;
      continue;
    }
    if (c == '"') {
      inString = true;
      continue;
    }
    if (c == openChar) {
      ++depth;
      continue;
    }
    if (c == closeChar && --depth == 0)
      return i;
  }
  return std::string::npos;
}

std::string jsonEscape(const std::string& s) {
  std::string out;
  const char* hex = "0123456789abcdef";
  for (unsigned char c : s) {
    switch (c) {
    case '\\':
      out += "\\\\";
      break;
    case '"':
      out += "\\\"";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    default:
      if (c < 0x20) {
        out += "\\u00";
        out += hex[(c >> 4) & 0xf];
        out += hex[c & 0xf];
      } else {
        out += static_cast<char>(c);
      }
      break;
    }
  }
  return out;
}

void canonicalize(Manifest& manifest) {
  for (ManifestUnit& unit : manifest.compilationUnits) {
    std::sort(unit.defines.begin(), unit.defines.end());
    std::sort(unit.includes.begin(), unit.includes.end());
  }
  std::sort(manifest.compilationUnits.begin(), manifest.compilationUnits.end(),
            [](const ManifestUnit& a, const ManifestUnit& b) {
              return std::tie(a.source, a.id, a.command, a.output) <
                     std::tie(b.source, b.id, b.command, b.output);
            });
}

void appendStringArray(std::string& json, const std::string& key,
                       const std::vector<std::string>& values, const std::string& indent) {
  if (values.empty()) {
    json += indent + "\"" + key + "\": [],\n";
    return;
  }
  json += indent + "\"" + key + "\": [\n";
  for (size_t i = 0; i < values.size(); ++i) {
    json += indent + "  \"" + jsonEscape(values[i]) + "\"";
    json += (i + 1 < values.size()) ? ",\n" : "\n";
  }
  json += indent + "],\n";
}

} // namespace

Manifest manifestFromScan(const std::vector<ScanEntry>& entries, ToolchainInfo toolchain) {
  Manifest manifest;
  manifest.toolchain = std::move(toolchain);
  std::vector<std::string> paths;
  for (const ScanEntry& entry : entries) {
    if (entry.tu)
      paths.push_back(entry.path);
  }
  std::sort(paths.begin(), paths.end());
  for (size_t i = 0; i < paths.size(); ++i) {
    ManifestUnit unit;
    std::ostringstream id;
    id << "tu-" << std::setw(4) << std::setfill('0') << (i + 1);
    unit.id = id.str();
    unit.source = paths[i];
    const std::string ext = core::fromFsPath(core::toFsPath(paths[i]).extension());
    unit.language = ext == ".c" ? "c" : "c++";
    manifest.compilationUnits.push_back(std::move(unit));
  }
  // Paths were sorted above; canonicalize also pins the model ordering.
  canonicalize(manifest);
  return manifest;
}

std::string manifestToJson(const Manifest& manifest) {
  Manifest out = manifest;
  canonicalize(out);
  std::string json = "{\n";
  json += "  \"version\": " + std::to_string(out.version) + ",\n";
  json += "  \"toolchain\": {\n";
  json += "    \"id\": \"" + jsonEscape(out.toolchain.id) + "\",\n";
  json += "    \"version\": \"" + jsonEscape(out.toolchain.version) + "\",\n";
  json += "    \"target\": \"" + jsonEscape(out.toolchain.target) + "\"\n";
  json += "  },\n";
  json += "  \"compilationUnits\": [\n";
  for (size_t i = 0; i < out.compilationUnits.size(); ++i) {
    const ManifestUnit& unit = out.compilationUnits[i];
    json += "    {\n";
    json += "      \"id\": \"" + jsonEscape(unit.id) + "\",\n";
    json += "      \"source\": \"" + jsonEscape(unit.source) + "\",\n";
    json += "      \"language\": \"" + jsonEscape(unit.language) + "\",\n";
    json += "      \"std\": \"" + jsonEscape(unit.standard) + "\",\n";
    json += "      \"command\": \"" + jsonEscape(unit.command) + "\",\n";
    appendStringArray(json, "defines", unit.defines, "      ");
    appendStringArray(json, "includes", unit.includes, "      ");
    json += "      \"output\": \"" + jsonEscape(unit.output) + "\",\n";
    json += std::string("      \"isGenerated\": ") + (unit.isGenerated ? "true" : "false") + "\n";
    json += "    }";
    json += (i + 1 < out.compilationUnits.size()) ? ",\n" : "\n";
  }
  json += "  ]\n}\n";
  return json;
}

Manifest loadManifest(const std::string& path) {
  Manifest manifest;
  std::ifstream in(core::toFsPath(path), std::ios::binary);
  if (!in) {
    manifest.error = "cannot open " + path;
    return manifest;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  const std::string text = ss.str();

  const size_t versionKey = text.find("\"version\"");
  const size_t toolchainKey = text.find("\"toolchain\"");
  if (versionKey == std::string::npos ||
      (toolchainKey != std::string::npos && versionKey > toolchainKey)) {
    manifest.error = "missing manifest version";
    return manifest;
  }
  size_t colon = text.find(':', versionKey + 9);
  if (colon == std::string::npos) {
    manifest.error = "malformed manifest version";
    return manifest;
  }
  size_t pos = skipSpace(text, colon + 1);
  if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos]))) {
    manifest.error = "malformed manifest version";
    return manifest;
  }
  int version = 0;
  while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]))) {
    version = version * 10 + (text[pos] - '0');
    ++pos;
  }
  if (version != 1) {
    manifest.error = "unsupported manifest version";
    return manifest;
  }
  manifest.version = version;

  if (toolchainKey != std::string::npos) {
    const size_t open = text.find('{', toolchainKey);
    if (open != std::string::npos) {
      const size_t close = findMatching(text, open, '{', '}');
      if (close == std::string::npos) {
        manifest.error = "malformed toolchain object";
        return manifest;
      }
      const std::string obj = text.substr(open, close - open + 1);
      auto id = stringValue(obj, "\"id\"");
      auto versionValue = stringValue(obj, "\"version\"");
      auto target = stringValue(obj, "\"target\"");
      if (!id || !versionValue || !target) {
        manifest.error = "malformed toolchain field";
        return manifest;
      }
      manifest.toolchain.id = *id;
      manifest.toolchain.version = *versionValue;
      manifest.toolchain.target = *target;
    }
  }

  const size_t unitsKey = text.find("\"compilationUnits\"");
  if (unitsKey == std::string::npos) {
    manifest.error = "missing compilationUnits";
    return manifest;
  }
  const size_t arrayOpen = text.find('[', unitsKey);
  if (arrayOpen == std::string::npos) {
    manifest.error = "missing compilationUnits array";
    return manifest;
  }
  const size_t arrayClose = findMatching(text, arrayOpen, '[', ']');
  if (arrayClose == std::string::npos) {
    manifest.error = "malformed compilationUnits array";
    return manifest;
  }
  const std::string array = text.substr(arrayOpen, arrayClose - arrayOpen + 1);
  size_t p = 1; // skip the opening '['
  while (p < array.size()) {
    p = skipSpace(array, p);
    while (p < array.size() && array[p] == ',') {
      ++p;
      p = skipSpace(array, p);
    }
    if (p < array.size() && array[p] == ']')
      break;
    if (p >= array.size() || array[p] != '{') {
      manifest.error = "malformed compilation unit";
      return manifest;
    }
    const size_t objClose = findMatching(array, p, '{', '}');
    if (objClose == std::string::npos) {
      manifest.error = "malformed compilation unit object";
      return manifest;
    }
    const std::string obj = array.substr(p, objClose - p + 1);
    ManifestUnit unit;
    auto id = stringValue(obj, "\"id\"");
    auto source = stringValue(obj, "\"source\"");
    auto language = stringValue(obj, "\"language\"");
    auto standard = stringValue(obj, "\"std\"");
    auto command = stringValue(obj, "\"command\"");
    auto output = stringValue(obj, "\"output\"");
    if (!id || !source || !language || !standard || !command || !output) {
      manifest.error = "malformed compilation unit field";
      return manifest;
    }
    unit.id = *id;
    unit.source = *source;
    unit.language = *language;
    unit.standard = *standard;
    unit.command = *command;
    unit.output = *output;
    bool malformed = false;
    if (!stringArrayValue(obj, "\"defines\"", unit.defines, malformed) ||
        !stringArrayValue(obj, "\"includes\"", unit.includes, malformed) ||
        !boolValue(obj, "\"isGenerated\"", unit.isGenerated, malformed)) {
      manifest.error = "malformed compilation unit array/bool";
      return manifest;
    }
    if (malformed) {
      manifest.error = "malformed compilation unit array/bool";
      return manifest;
    }
    manifest.compilationUnits.push_back(std::move(unit));
    p = objClose + 1;
  }

  canonicalize(manifest);
  return manifest;
}

bool saveManifest(const Manifest& manifest, const std::string& path, std::string& error) {
  error.clear();
  std::ofstream out(core::toFsPath(path), std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  out << manifestToJson(manifest);
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  return true;
}

} // namespace kagami::capture
