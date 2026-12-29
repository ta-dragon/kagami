// src/kagami/core/json_reader.cpp — strict JSON reader (T-82).

#include "core/json_reader.h"

#include <cctype>

namespace kagami::core {

namespace {

constexpr int kMaxDepth = 64;

struct Reader {
  const std::string& s;
  size_t pos = 0;
  std::string error;

  bool fail(const std::string& what) {
    size_t line = 1, column = 1;
    for (size_t i = 0; i < pos && i < s.size(); ++i) {
      if (s[i] == '\n') {
        ++line;
        column = 1;
      } else {
        ++column;
      }
    }
    error = "line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + what;
    return false;
  }

  void skipSpace() {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n'))
      ++pos;
  }

  bool consume(char c) {
    skipSpace();
    if (pos >= s.size() || s[pos] != c)
      return false;
    ++pos;
    return true;
  }

  bool hex4(unsigned& out) {
    out = 0;
    for (int i = 0; i < 4; ++i, ++pos) {
      if (pos >= s.size() || !std::isxdigit(static_cast<unsigned char>(s[pos])))
        return fail("invalid \\u escape");
      const char c = s[pos];
      out = out * 16 + (c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return true;
  }

  static void appendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
      return;
    }
    const int tail = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
    const unsigned lead = tail == 1 ? 0xC0 : tail == 2 ? 0xE0 : 0xF0;
    out += static_cast<char>(lead | (cp >> (6 * tail)));
    for (int i = tail - 1; i >= 0; --i)
      out += static_cast<char>(0x80 | ((cp >> (6 * i)) & 0x3F));
  }

  bool string(std::string& out) {
    if (!consume('"'))
      return fail("expected a string");
    while (pos < s.size()) {
      const char c = s[pos];
      if (static_cast<unsigned char>(c) < 0x20)
        return fail("control character in string");
      ++pos;
      if (c == '"')
        return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos >= s.size())
        break;
      const char e = s[pos++];
      switch (e) {
      case '"':
      case '\\':
      case '/':
        out += e;
        break;
      case 'b':
        out += '\b';
        break;
      case 'f':
        out += '\f';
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
      case 'u': {
        unsigned cp = 0;
        if (!hex4(cp))
          return false;
        if (cp >= 0xD800 && cp <= 0xDBFF) {
          unsigned low = 0;
          if (s.compare(pos, 2, "\\u") != 0)
            return fail("unpaired surrogate");
          pos += 2;
          if (!hex4(low))
            return false;
          if (low < 0xDC00 || low > 0xDFFF)
            return fail("unpaired surrogate");
          cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
          return fail("unpaired surrogate");
        }
        appendUtf8(out, cp);
        break;
      }
      default:
        --pos;
        return fail("invalid escape");
      }
    }
    return fail("unterminated string");
  }

  bool digits() {
    const size_t start = pos;
    while (pos < s.size() && std::isdigit(static_cast<unsigned char>(s[pos])))
      ++pos;
    return pos > start;
  }

  bool number(Json& out) {
    const size_t start = pos;
    if (s[pos] == '-')
      ++pos;
    if (pos < s.size() && s[pos] == '0')
      ++pos;
    else if (!digits())
      return fail("invalid value");
    if (pos < s.size() && s[pos] == '.') {
      ++pos;
      if (!digits())
        return fail("invalid number");
    }
    if (pos < s.size() && (s[pos] == 'e' || s[pos] == 'E')) {
      ++pos;
      if (pos < s.size() && (s[pos] == '+' || s[pos] == '-'))
        ++pos;
      if (!digits())
        return fail("invalid number");
    }
    out.type = Json::Type::Number;
    out.text = s.substr(start, pos - start);
    return true;
  }

  bool value(Json& out, int depth) {
    if (depth > kMaxDepth)
      return fail("nesting too deep");
    skipSpace();
    if (pos >= s.size())
      return fail("unexpected end of input");
    const char c = s[pos];
    if (c == '"') {
      out.type = Json::Type::String;
      return string(out.text);
    }
    if (c == '[') {
      out.type = Json::Type::Array;
      ++pos;
      if (consume(']'))
        return true;
      do {
        out.items.emplace_back();
        if (!value(out.items.back(), depth + 1))
          return false;
      } while (consume(','));
      return consume(']') || fail("expected ',' or ']'");
    }
    if (c == '{') {
      out.type = Json::Type::Object;
      ++pos;
      if (consume('}'))
        return true;
      do {
        out.members.emplace_back();
        skipSpace();
        if (!string(out.members.back().first))
          return false;
        if (!consume(':'))
          return fail("expected ':'");
        if (!value(out.members.back().second, depth + 1))
          return false;
      } while (consume(','));
      return consume('}') || fail("expected ',' or '}'");
    }
    for (const char* word : {"true", "false", "null"}) {
      const std::string w = word;
      if (s.compare(pos, w.size(), w) == 0) {
        pos += w.size();
        out.type = w == "null" ? Json::Type::Null : Json::Type::Bool;
        out.boolean = w == "true";
        return true;
      }
    }
    return number(out);
  }
};

} // namespace

const Json* Json::find(const std::string& key) const {
  for (auto it = members.rbegin(); it != members.rend(); ++it) {
    if (it->first == key)
      return &it->second;
  }
  return nullptr;
}

bool parseJson(const std::string& text, Json& out, std::string& error) {
  Reader reader{text};
  if (text.rfind("\xEF\xBB\xBF", 0) == 0)
    reader.pos = 3;
  out = Json{};
  bool ok = reader.value(out, 0);
  if (ok) {
    reader.skipSpace();
    if (reader.pos != text.size())
      ok = reader.fail("unexpected data after the value");
  }
  error = reader.error;
  return ok;
}

std::string jsonQuote(const std::string& value) {
  static const char hex[] = "0123456789abcdef";
  std::string out = "\"";
  for (const char c : value) {
    const auto u = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\r') {
      out += "\\r";
    } else if (c == '\t') {
      out += "\\t";
    } else if (u < 0x20) {
      out += "\\u00";
      out += hex[u >> 4];
      out += hex[u & 0xf];
    } else {
      out += c;
    }
  }
  return out + "\"";
}

} // namespace kagami::core
