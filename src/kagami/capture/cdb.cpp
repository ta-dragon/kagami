// src/kagami/capture/cdb.cpp — Capture.CDB (T-45).

#include "capture/cdb.h"

#include "core/path.h"

#include <fstream>
#include <optional>
#include <sstream>

namespace kagami::capture {

namespace {

/// Parse a JSON string starting at/after pos (handles \" and \\).
std::optional<std::string> parseJsonString(const std::string& s, size_t& pos) {
  while (pos < s.size() && isspace(static_cast<unsigned char>(s[pos])))
    ++pos;
  if (pos >= s.size() || s[pos] != '"')
    return std::nullopt;
  ++pos; // opening quote
  std::string out;
  while (pos < s.size()) {
    char c = s[pos++];
    if (c == '\\' && pos < s.size()) {
      out += s[pos++];
      continue;
    }
    if (c == '"')
      return out;
    out += c;
  }
  return std::nullopt;
}

/// Find "key": value (string) within obj text.
std::optional<std::string> stringValue(const std::string& obj, const std::string& key) {
  size_t pos = obj.find(key);
  if (pos == std::string::npos)
    return std::nullopt;
  pos += key.size();
  size_t colon = obj.find(':', pos);
  if (colon == std::string::npos)
    return std::nullopt;
  pos = colon + 1;
  return parseJsonString(obj, pos);
}

/// Find "arguments": [ "a", "b", ... ] and join with spaces.
std::optional<std::string> argumentsValue(const std::string& obj) {
  size_t pos = obj.find("\"arguments\"");
  if (pos == std::string::npos)
    return std::nullopt;
  pos = obj.find('[', pos);
  if (pos == std::string::npos)
    return std::nullopt;
  ++pos;
  std::string joined;
  while (pos < obj.size()) {
    while (pos < obj.size() && (isspace(static_cast<unsigned char>(obj[pos])) || obj[pos] == ','))
      ++pos;
    if (pos >= obj.size() || obj[pos] == ']')
      return joined;
    if (obj[pos] != '"')
      return std::nullopt;
    auto part = parseJsonString(obj, pos);
    if (!part)
      return std::nullopt;
    if (!joined.empty())
      joined += " ";
    joined += *part;
  }
  return std::nullopt;
}
} // namespace

CompileDB loadCompileDB(const std::string& path) {
  CompileDB db;
  std::ifstream in(core::toFsPath(path));
  if (!in) {
    db.error = "cannot open " + path;
    return db;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  std::string s = ss.str();

  size_t fpos = 0;
  while ((fpos = s.find("\"file\"", fpos)) != std::string::npos) {
    size_t objStart = s.rfind('{', fpos);
    size_t objEnd = s.find('}', fpos);
    if (objStart == std::string::npos || objEnd == std::string::npos || objEnd < fpos) {
      fpos += 6;
      continue;
    }
    std::string obj = s.substr(objStart, objEnd - objStart + 1);
    auto file = stringValue(obj, "\"file\"");
    if (!file) {
      fpos = objEnd + 1;
      continue;
    }
    std::string command;
    if (auto c = stringValue(obj, "\"command\""))
      command = *c;
    else if (auto a = argumentsValue(obj))
      command = *a;
    if (!command.empty())
      db.tuToCommand[*file] = command;
    fpos = objEnd + 1;
  }
  if (db.tuToCommand.empty())
    db.error = "no TU entries";
  return db;
}

std::string lookupCommand(const CompileDB& db, const std::string& file) {
  auto it = db.tuToCommand.find(file);
  return it == db.tuToCommand.end() ? std::string() : it->second;
}

} // namespace kagami::capture