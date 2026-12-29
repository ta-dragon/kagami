// src/kagami/core/json_reader.h — a small strict JSON (RFC 8259) reader.
//
// Used for compile_commands.json and the build capture log. A UTF-8 BOM is
// accepted; errors carry "line L, column C".

#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kagami::core {

struct Json {
  enum class Type { Null, Bool, Number, String, Array, Object };
  Type type = Type::Null;
  bool boolean = false;
  std::string text; ///< string value, or the number as written
  std::vector<Json> items;
  std::vector<std::pair<std::string, Json>> members;

  bool isString() const { return type == Type::String; }
  /// Member of an object; nullptr when absent. The last duplicate wins.
  const Json* find(const std::string& key) const;
};

/// False with `error` when `text` is not exactly one JSON value.
bool parseJson(const std::string& text, Json& out, std::string& error);

/// `value` as a quoted JSON string.
std::string jsonQuote(const std::string& value);

} // namespace kagami::core
