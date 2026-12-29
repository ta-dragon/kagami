// src/kagami/core/path.cpp — shared path handling (T-75, R26).

#include "core/path.h"

#include <algorithm>
#include <cctype>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace kagami::core {

namespace {

/// Case folding for comparison only (Windows file systems ignore case).
std::string fold(const std::string& path) {
#ifdef _WIN32
  std::wstring wide = toFsPath(path).generic_wstring();
  if (!wide.empty())
    CharLowerBuffW(wide.data(), static_cast<DWORD>(wide.size()));
  return fromFsPath(std::filesystem::path(wide));
#else
  return path;
#endif
}

std::vector<std::string> components(const std::string& path) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = path.find('/', start);
    if (end == std::string::npos)
      end = path.size();
    if (end > start)
      out.push_back(path.substr(start, end - start));
    start = end + 1;
  }
  return out;
}

} // namespace

std::filesystem::path toFsPath(const std::string& utf8) {
  try {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
  } catch (const std::exception&) {
    return std::filesystem::path(utf8); // not UTF-8: keep the bytes usable
  }
}

std::string fromFsPath(const std::filesystem::path& path) {
  const std::u8string text = path.generic_u8string();
  return std::string(text.begin(), text.end());
}

std::string normalizePath(const std::string& path) {
  if (path.empty())
    return path;
  std::string slashed = path;
  std::replace(slashed.begin(), slashed.end(), '\\', '/');
  std::string out = fromFsPath(toFsPath(slashed).lexically_normal());
  if (out.size() > 1 && out[1] == ':' && (out.size() == 2 || out[2] == '/'))
    out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  while (out.size() > 1 && out.back() == '/' && out[out.size() - 2] != ':')
    out.pop_back();
  return out;
}

bool isAbsolutePath(const std::string& path) {
  if (!path.empty() && (path[0] == '/' || path[0] == '\\'))
    return true;
  return path.size() > 2 && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
}

std::string absolutePath(const std::string& path, const std::string& base) {
  if (path.empty())
    return path;
  std::string full = normalizePath(path);
  if (!isAbsolutePath(full) && !base.empty())
    full = normalizePath(base + "/" + full);
#ifndef _WIN32
  // A drive path (a build recorded on Windows) is not relative to anything here.
  if (full.size() > 2 && full[1] == ':' && full[2] == '/')
    return full;
#endif
  std::error_code ec;
  std::filesystem::path result = std::filesystem::absolute(toFsPath(full), ec);
  if (ec)
    return full;
  const std::filesystem::path canonical = std::filesystem::weakly_canonical(result, ec);
  if (!ec)
    result = canonical;
  return normalizePath(fromFsPath(result));
}

std::string pathKey(const std::string& path, const std::string& base) {
  return fold(absolutePath(path, base));
}

bool samePath(const std::string& a, const std::string& b) {
  return fold(normalizePath(a)) == fold(normalizePath(b));
}

std::string projectRelative(const std::string& path, const std::string& root) {
  if (path.empty() || root.empty())
    return normalizePath(path);
  const std::string full = absolutePath(path);
  const std::vector<std::string> parts = components(full);
  const std::vector<std::string> prefix = components(absolutePath(root));
  if (parts.size() <= prefix.size())
    return full;
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (fold(parts[i]) != fold(prefix[i]))
      return full;
  }
  std::string out = parts[prefix.size()];
  for (size_t i = prefix.size() + 1; i < parts.size(); ++i)
    out += "/" + parts[i];
  return out;
}

std::string pathToUri(const std::string& path) {
  static const char hex[] = "0123456789ABCDEF";
  const std::string normal = normalizePath(path);
  const bool absolute = isAbsolutePath(normal);
  std::string out;
  if (absolute)
    out = normal.rfind("//", 0) == 0 ? "file:" : (normal[0] == '/' ? "file://" : "file:///");
  for (size_t i = 0; i < normal.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(normal[i]);
    const bool drive = absolute && i == 1 && c == ':';
    if (std::isalnum(c) && c < 0x80) {
      out += static_cast<char>(c);
    } else if (drive ||
               std::string("-._~/!$'()+,;=@").find(static_cast<char>(c)) != std::string::npos) {
      out += static_cast<char>(c);
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0xf];
    }
  }
  return out;
}

} // namespace kagami::core
