// src/kagami/report/html.cpp — Report.Html (T-58).

#include "report/html.h"

#include "core/path.h"

#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace kagami::report {

namespace {

std::string htmlEscape(const std::string& value) {
  std::string out;
  for (char c : value) {
    switch (c) {
    case '&':
      out += "&amp;";
      break;
    case '<':
      out += "&lt;";
      break;
    case '>':
      out += "&gt;";
      break;
    case '"':
      out += "&quot;";
      break;
    case '\'':
      out += "&#39;";
      break;
    default:
      out += c;
      break;
    }
  }
  return out;
}

void appendResult(std::string& html, const analysis::AnalysisResult& result) {
  std::string heading = result.file;
  if (!result.function.empty())
    heading += " / " + result.function;
  if (heading.empty())
    heading = "KAGAMI analysis result";

  html += "<section class=\"result\">\n";
  html += "<h2>" + htmlEscape(heading) + "</h2>\n";
  html += "<pre>" + htmlEscape(analysis::resultToJson(result)) + "</pre>\n";
  html += "</section>\n";
}

void appendIncompleteTus(std::string& html, const std::vector<core::TuRecord>& tus) {
  if (tus.empty())
    return;
  html += "<section class=\"incomplete\">\n<h2>Incomplete translation units: " +
          std::to_string(tus.size()) + "</h2>\n<ul>\n";
  for (const core::TuRecord& tu : tus) {
    html += "<li>" + htmlEscape(tu.file) + " (" + core::tuStatusName(tu.status) + ")<pre>";
    for (const core::TuDiagnostic& d : tu.diagnostics)
      html += htmlEscape(core::formatDiagnostic(d)) + "\n";
    html += "</pre></li>\n";
  }
  html += "</ul>\n</section>\n";
}

bool writeText(const std::string& path, const std::string& text, std::string& error) {
  const std::filesystem::path output = core::toFsPath(path);
  std::error_code ec;
  if (output.has_parent_path()) {
    std::filesystem::create_directories(output.parent_path(), ec);
    if (ec) {
      error = "cannot create report directory: " + ec.message();
      return false;
    }
  }
  std::ofstream out(output, std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  out << text;
  if (!out) {
    error = "cannot write " + path;
    return false;
  }
  return true;
}

} // namespace

HtmlResult htmlToHtml(const Report& report, const HtmlOptions& options) {
  HtmlResult out;
  if (!report.error.empty()) {
    out.error = report.error;
    return out;
  }

  Report canonical = report;
  canonicalizeReport(canonical);
  out.results = canonical.results.size();
  for (const analysis::AnalysisResult& result : canonical.results)
    out.defects += result.defects.size();

  const std::string title = options.title.empty() ? "KAGAMI Report" : options.title;
  std::string html = "<!doctype html>\n<html lang=\"en\">\n<head>\n";
  html += "<meta charset=\"utf-8\">\n";
  html += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
  html += "<title>" + htmlEscape(title) + "</title>\n";
  html += "<style>body{font-family:sans-serif;margin:2rem}"
          ".metrics{padding:1rem;border:1px solid #999}"
          ".result{margin:2rem 0}pre{white-space:pre-wrap}</style>\n";
  html += "</head>\n<body>\n<header>\n";
  html += "<h1>" + htmlEscape(title) + "</h1>\n";
  if (!options.snapshotId.empty())
    html += "<p class=\"snapshot\">Snapshot: " + htmlEscape(options.snapshotId) + "</p>\n";
  html += "</header>\n<main>\n";
  html += "<section class=\"metrics\">\n";
  html += "<p>Results: " + std::to_string(out.results) + "</p>\n";
  html += "<p>Defects: " + std::to_string(out.defects) + "</p>\n";
  html += "<p>Filtered: " + std::to_string(canonical.defectsFiltered) + "</p>\n";
  html += "</section>\n";

  appendIncompleteTus(html, canonical.incompleteTus);

  for (const analysis::AnalysisResult& result : canonical.results)
    appendResult(html, result);

  html += "</main>\n</body>\n</html>\n";
  out.html = std::move(html);
  return out;
}

bool saveHtml(const std::string& path, const Report& report, const HtmlOptions& options,
              std::string& error) {
  error.clear();
  auto html = htmlToHtml(report, options);
  if (!html.error.empty()) {
    error = html.error;
    return false;
  }
  return writeText(path, html.html, error);
}

} // namespace kagami::report
