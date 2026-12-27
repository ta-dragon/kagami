// src/kagami/report/html.h — Report.Html (T-58).
//
// Spec trace: docs/spec/02-architecture.md §6.5;
// docs/impl/0003 T-58 (depends T-56; consumes Report.results).
//
// v0 approach: a self-contained deterministic HTML report:
//   - HtmlOptions.title is HTML-escaped in both <title> and <h1>; an empty
//     title defaults to KAGAMI Report. HtmlOptions.snapshotId, when nonempty,
//     is emitted as an escaped snapshot label.
//   - htmlToHtml copies the Report and calls canonicalizeReport so HTML uses
//     the same result/defect ordering contract as the JSON backend. The
//     original Report is not modified.
//   - Each AnalysisResult is rendered as a section containing its escaped
//     resultToJson document in <pre>. This preserves the complete v0 model,
//     including run-local defect ids, CWE/standards, locations, events and
//     notes, without adding a second lossy HTML data model.
//   - The document has inline CSS and no external assets. Triage operations,
//     code highlights and dashboard navigation land later.
//   - HtmlResult.results/defects count the emitted function results and defect
//     details. Report.error is propagated and produces an empty HTML string.
//   - saveHtml creates parent directories and writes with truncate/write;
//     atomic rename and report CLI wiring land later.

#pragma once

#include "report/json.h"

#include <cstddef>
#include <string>

namespace kagami::report {

struct HtmlOptions {
  std::string title = "KAGAMI Report"; ///< escaped document/report title
  std::string snapshotId;              ///< empty omits the snapshot label
};

struct HtmlResult {
  std::string html;   ///< compact self-contained HTML, empty on error
  size_t results = 0; ///< emitted AnalysisResult section count
  size_t defects = 0; ///< emitted defect detail count (duplicates preserved)
  std::string error;
};

HtmlResult htmlToHtml(const Report& report, const HtmlOptions& options = {});

/// Write htmlToHtml to path, creating parent directories as needed.
bool saveHtml(const std::string& path, const Report& report, const HtmlOptions& options,
              std::string& error);

} // namespace kagami::report
