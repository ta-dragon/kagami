// src/kagami/core/path.h — the one place that handles file paths (T-75, R26).
//
// Every std::string path in KAGAMI is UTF-8 and may use '/' or '\'. Comparison,
// storage keys and report output all go through these functions.

#pragma once

#include <filesystem>
#include <string>

namespace kagami::core {

/// UTF-8 → std::filesystem::path (never through the ANSI codepage).
std::filesystem::path toFsPath(const std::string& utf8);

/// std::filesystem::path → UTF-8 with '/' separators.
std::string fromFsPath(const std::filesystem::path& path);

/// Lexical form: '/' separators, "." / ".." collapsed, upper-case drive letter.
/// No file system access; a relative path stays relative.
std::string normalizePath(const std::string& path);

/// Absolute form of path, resolved against base (empty → current directory).
/// Existing files get their on-disk spelling (case, long names, links).
std::string absolutePath(const std::string& path, const std::string& base = {});

/// Comparison key of absolutePath; case-insensitive on Windows.
std::string pathKey(const std::string& path, const std::string& base = {});

/// Lexical equality of two paths; case-insensitive on Windows.
bool samePath(const std::string& a, const std::string& b);

/// path relative to root when it is inside it, otherwise the absolute path.
/// An empty root only normalizes.
std::string projectRelative(const std::string& path, const std::string& root);

/// True for "C:/x", "//server/share" and "/x".
bool isAbsolutePath(const std::string& path);

/// RFC 3986 form of a path: percent-encoded relative reference for relative
/// paths, a file: URI for absolute ones.
std::string pathToUri(const std::string& path);

} // namespace kagami::core
