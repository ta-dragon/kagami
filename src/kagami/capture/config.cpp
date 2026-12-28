// src/kagami/capture/config.cpp — Capture.Config (T-44).

#include "capture/config.h"

#include "core/path.h"

#include <fstream>
#include <sstream>

namespace kagami::capture {

namespace {

std::string trim(const std::string& s) {
  size_t b = s.find_first_not_of(" \t\r\n");
  if (b == std::string::npos)
    return "";
  size_t e = s.find_last_not_of(" \t\r\n");
  return s.substr(b, e - b + 1);
}

std::string afterColon(const std::string& line, const std::string& key) {
  auto pos = line.find(key);
  if (pos == std::string::npos)
    return "";
  return trim(line.substr(pos + key.size()));
}

enum class Mode { None, Checkers, Suppressions };

void finalizeSuppression(Config& cfg, Suppression& cur) {
  if (!cur.file.empty())
    cfg.suppressions.push_back(cur);
  cur = Suppression{};
}
} // namespace

Config loadConfig(const std::string& path) {
  Config cfg;
  std::ifstream in(core::toFsPath(path));
  if (!in) {
    cfg.error = "cannot open " + path;
    return cfg;
  }
  Mode mode = Mode::None;
  Suppression cur;
  std::string line;
  while (std::getline(in, line)) {
    std::string t = trim(line);
    if (t.empty() || t[0] == '#')
      continue;

    if (t.rfind("checkLevel:", 0) == 0) {
      finalizeSuppression(cfg, cur);
      mode = Mode::None;
      std::string v = afterColon(t, "checkLevel:");
      try {
        int n = std::stoi(v);
        if (n >= 1 && n <= 3)
          cfg.checkLevel = n;
        else
          cfg.error = "invalid checkLevel: " + v;
      } catch (...) {
        cfg.error = "invalid checkLevel: " + v;
      }
      continue;
    }
    if (t == "checkers:") {
      finalizeSuppression(cfg, cur);
      mode = Mode::Checkers;
      continue;
    }
    if (t == "suppressions:") {
      finalizeSuppression(cfg, cur);
      mode = Mode::Suppressions;
      continue;
    }
    if (t.rfind("version:", 0) == 0 || t.rfind("unknown", 0) == 0 ||
        t.find(": ") != std::string::npos && t[0] != '-' && t[0] != ' ' && mode == Mode::None) {
      // Unknown top-level key → ignore.
      continue;
    }

    if (mode == Mode::Checkers) {
      if (t.rfind("- ", 0) == 0) {
        std::string rest = trim(t.substr(2));
        auto colon = rest.find(": ");
        if (colon != std::string::npos) {
          std::string id = trim(rest.substr(0, colon));
          std::string val = trim(rest.substr(colon + 2));
          if (val == "on")
            cfg.checkerEnabled[id] = true;
          else if (val == "off")
            cfg.checkerEnabled[id] = false;
        }
      }
      continue;
    }
    if (mode == Mode::Suppressions) {
      if (t.rfind("- file:", 0) == 0) {
        finalizeSuppression(cfg, cur);
        cur.file = afterColon(t, "- file:");
        continue;
      }
      std::string tl = trim(t);
      if (tl.rfind("line:", 0) == 0) {
        try {
          cur.line = std::stoi(afterColon(tl, "line:"));
        } catch (...) {
          cur.line = 0;
        }
        continue;
      }
      if (tl.rfind("checker:", 0) == 0) {
        cur.checker = afterColon(tl, "checker:");
        continue;
      }
      if (!tl.empty() && tl[0] != '-' && tl[0] != ' ') {
        finalizeSuppression(cfg, cur);
        mode = Mode::None;
      }
      continue;
    }
  }
  finalizeSuppression(cfg, cur);
  return cfg;
}

Config mergeConfigs(const Config& base, const Config& over) {
  Config out = base;
  if (!over.error.empty())
    out.error = over.error;
  if (over.checkLevel != 0)
    out.checkLevel = over.checkLevel; // override wins
  for (const auto& [id, enabled] : over.checkerEnabled)
    out.checkerEnabled[id] = enabled;
  out.suppressions.insert(out.suppressions.end(), over.suppressions.begin(),
                          over.suppressions.end());
  return out;
}

} // namespace kagami::capture