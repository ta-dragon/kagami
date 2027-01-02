// src/kagami/checkers/index_checks.h — T-102: mistakes around indexes and range
// checks that are visible in one function:
//   - `s[strlen(s) - 1]`, also through a variable, and `p[n - 1]` with an `n`
//     decoded from data, where nothing says that it is not zero;
//   - an index used and only afterwards tested (`a[i] && i < n`,
//     `p[s - 1] == ' ' && s > 0`);
//   - a range check that adds two unsigned values decoded from data and can
//     wrap around (`off + len > size`).
// The rules read the conditions that stand before the access, not the paths: a
// condition that mentions the string, the index or the length at all keeps the
// rule quiet.

#pragma once

#include "analysis/checker.h"
#include "ir/ir.h"

#include <vector>

namespace kagami::checkers {

enum class IndexRule {
  Before, ///< before the start of the object (BACKWARD_BUFFER_OVERFLOW)
  After,  ///< past the end (FORWARD_BUFFER_OVERFLOW)
  Wraps,  ///< the sum in a bounds check (INTEGER_OVERFLOW)
};

/// The findings of one kind in the unit; `base` carries the checker's defaults.
std::vector<analysis::AnalysisResult> indexMistakes(const ir::TranslationUnit& tu, IndexRule rule,
                                                    const analysis::Defect& base);

} // namespace kagami::checkers
