// src/kagami/capture/macros.cpp — Capture.Macros (T-48).

#include "capture/macros.h"

#include "core/path.h"

#include "frontend/clang_frontend.h"
#include "ir/ir_dump.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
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

bool identifierStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }

bool identifierChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::vector<std::string> functionNames(const ir::TranslationUnit& tu) {
  std::vector<std::string> names;
  for (ir::Node* fn : ir::collectFunctions(tu)) {
    if (fn && !fn->name.empty())
      names.push_back(fn->name);
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  return names;
}

std::vector<std::string> difference(const std::vector<std::string>& a,
                                    const std::vector<std::string>& b) {
  std::vector<std::string> out;
  std::set_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(out));
  return out;
}

bool parseDefineLine(const std::string& line, const std::string& file, unsigned lineNo,
                     MacroDefinition& out) {
  std::string text = trim(line);
  if (text.empty() || text.front() != '#')
    return false;
  size_t p = 1;
  while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p])))
    ++p;
  if (text.compare(p, 6, "define") != 0)
    return false;
  p += 6;
  while (p < text.size() && std::isspace(static_cast<unsigned char>(text[p])))
    ++p;
  if (p >= text.size() || !identifierStart(text[p]))
    return false;
  const size_t nameStart = p;
  ++p;
  while (p < text.size() && identifierChar(text[p]))
    ++p;
  out.name = text.substr(nameStart, p - nameStart);
  out.functionLike = p < text.size() && text[p] == '(';
  out.definition = trim(text.substr(p));
  out.file = file;
  out.line = lineNo;
  return !out.name.empty();
}

} // namespace

MacroCapture captureMacros(const std::string& path, std::vector<std::string> clangArgs) {
  MacroCapture capture;
  std::ifstream in(core::toFsPath(path), std::ios::binary);
  if (!in) {
    capture.error = "cannot open " + path;
    return capture;
  }

  std::string line;
  unsigned lineNo = 0;
  while (std::getline(in, line)) {
    ++lineNo;
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    MacroDefinition definition;
    if (parseDefineLine(line, path, lineNo, definition))
      capture.macros.push_back(std::move(definition));
  }

  for (size_t i = 0; i < clangArgs.size(); ++i) {
    const std::string& arg = clangArgs[i];
    std::string define;
    if (arg == "-D" && i + 1 < clangArgs.size())
      define = clangArgs[++i];
    else if (arg.rfind("-D", 0) == 0 && arg.size() > 2)
      define = arg.substr(2);
    if (!define.empty())
      capture.defines.push_back(define);
  }
  std::sort(capture.defines.begin(), capture.defines.end());
  std::sort(capture.macros.begin(), capture.macros.end(),
            [](const MacroDefinition& a, const MacroDefinition& b) {
              return std::tie(a.file, a.line, a.name) < std::tie(b.file, b.line, b.name);
            });
  return capture;
}

MacroDiff diffMacroBranches(const std::string& path, const std::vector<std::string>& baseArgs,
                            const std::vector<std::string>& variantArgs) {
  MacroDiff diff;
  frontend::ClangFrontend frontend;
  frontend::ParseOptions baseOpts;
  baseOpts.clangArgs = baseArgs;
  auto base = frontend.parse(path, baseOpts);
  if (!base.ok) {
    diff.error = "base parse failed: " + base.error;
    return diff;
  }
  frontend::ParseOptions variantOpts;
  variantOpts.clangArgs = variantArgs;
  auto variant = frontend.parse(path, variantOpts);
  if (!variant.ok) {
    diff.error = "variant parse failed: " + variant.error;
    return diff;
  }

  diff.baseJson = ir::dumpJson(base.tu);
  diff.variantJson = ir::dumpJson(variant.tu);
  diff.baseFunctions = functionNames(base.tu);
  diff.variantFunctions = functionNames(variant.tu);
  diff.added = difference(diff.variantFunctions, diff.baseFunctions);
  diff.removed = difference(diff.baseFunctions, diff.variantFunctions);
  diff.astChanged = diff.baseJson != diff.variantJson;
  diff.ok = true;
  return diff;
}

} // namespace kagami::capture
