// src/kagami/backend/suppress.h — Backend.Suppress (T-52).
//
// Spec trace: docs/spec/04-interfaces.md §3;
// docs/spec/02-architecture.md §6.1 suppression table;
// docs/impl/0003 T-52 (depends T-49).
//
// v0 approach: file/line/checker suppression subset:
//   - SuppressionRule.file empty = any file; otherwise exact path match
//     after normalizing backslashes and a leading "./".
//   - SuppressionRule.line <= 0 = any line; positive values require an
//     exact defect.location.line match.
//   - SuppressionRule.checker empty = any checker; otherwise exact
//     checker id match. Function/expr scopes and checker lists land later.
//   - matchingSuppressionRules returns every matching rule sorted by
//     (file, line, checker, reason), so input rule order is immaterial;
//     isSuppressed is a convenience returning the first reason.
//   - Store::insertSuppression/listSuppressions provide the §6.1
//     suppression row API with prepared statements and ORDER BY id.
//   - v0 limitations: no glob pathFilters, no function/expr scope, no
//     expiry evaluation; rows are schema/store data only.

#pragma once

#include <string>
#include <vector>

#include "backend/store.h"

namespace kagami::backend {

struct SuppressionRule {
  std::string file;    ///< empty = any file
  int line = 0;        ///< <= 0 = any line
  std::string checker; ///< empty = any checker
  std::string reason;
};

/// Return all matching rules in deterministic order.
std::vector<SuppressionRule> matchingSuppressionRules(const analysis::Defect& defect,
                                                      const std::vector<SuppressionRule>& rules);

/// Convenience: true when any rule matches; optional first reason output.
bool isSuppressed(const analysis::Defect& defect, const std::vector<SuppressionRule>& rules,
                  std::string* reason = nullptr);

} // namespace kagami::backend
