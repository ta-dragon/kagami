// src/kagami/capture/capture.cpp — Capture.Scan (T-43).

#include "capture/capture.h"

#include "core/path.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace kagami::capture {

namespace {

const std::vector<std::string> kDefaultExts = {".c", ".cpp", ".cc", ".cxx"};

std::string escapeJson(const std::string& s) {
  std::string out;
  for (char c : s) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    default:
      out += c;
      break;
    }
  }
  return out;
}
} // namespace

std::string manifestJson(const std::vector<ScanEntry>& entries) {
  std::vector<std::string> tus, skipped;
  for (const auto& e : entries) {
    if (e.tu)
      tus.push_back(e.path);
    else
      skipped.push_back(e.path);
  }
  std::sort(tus.begin(), tus.end());
  std::sort(skipped.begin(), skipped.end());
  std::string json = "{\n  \"version\": 1,\n  \"tus\": [\n";
  for (size_t i = 0; i < tus.size(); ++i) {
    json += "    \"" + escapeJson(tus[i]) + "\"";
    json += (i + 1 < tus.size()) ? ",\n" : "\n";
  }
  json += "  ],\n  \"skipped\": [\n";
  for (size_t i = 0; i < skipped.size(); ++i) {
    json += "    \"" + escapeJson(skipped[i]) + "\"";
    json += (i + 1 < skipped.size()) ? ",\n" : "\n";
  }
  json += "  ]\n}\n";
  return json;
}

ScanResult scanDir(const ScanOptions& opts) {
  ScanResult result;
  const std::vector<std::string>* exts = opts.extensions.empty() ? &kDefaultExts : &opts.extensions;
  std::error_code ec;
  const std::filesystem::path root = core::toFsPath(opts.dir);
  if (!std::filesystem::exists(root, ec) || !std::filesystem::is_directory(root, ec)) {
    result.manifestJson = manifestJson(result.entries); // empty arrays
    return result;
  }
  std::filesystem::recursive_directory_iterator it(root, ec);
  std::filesystem::recursive_directory_iterator end;
  for (; it != end; it.increment(ec)) {
    if (ec) {
      ec.clear();
      continue;
    }
    const auto& entry = *it;
    // KAGAMI's own data directory is never part of the work list.
    if (entry.is_directory() && entry.path().filename() == ".kagami") {
      it.disable_recursion_pending();
      continue;
    }
    if (!entry.is_regular_file())
      continue;
    std::string path = core::fromFsPath(entry.path());
    std::string ext = core::fromFsPath(entry.path().extension());
    bool match = std::find(exts->begin(), exts->end(), ext) != exts->end();
    result.entries.push_back({path, match});
  }
  std::sort(result.entries.begin(), result.entries.end(),
            [](const ScanEntry& a, const ScanEntry& b) { return a.path < b.path; });
  result.manifestJson = manifestJson(result.entries);
  return result;
}

} // namespace kagami::capture