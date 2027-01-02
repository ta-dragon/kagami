// src/kagami/checkers/checked_bytes.h — reads past what was checked (T-96).
//
// A parser checks that so many bytes are there and then reads more of them:
// `if (ep - p < 4) return; ... p[6]`, a captured-length macro of a header
// followed by the fields of a larger one. The check is the author's own
// statement of what the pointer is known to hold.

#pragma once

#include "ir/ir.h"

#include <map>
#include <string>
#include <vector>

namespace kagami::checkers {

struct ShortCheck {
  enum class Why {
    PastCheck,    ///< more bytes than a check before it covers
    BeforeCheck,  ///< read first, checked afterwards
    AfterLoop,    ///< read where a loop may have stopped at the end
    BeforeBound,  ///< read in a condition before it tests the position
    UnboundedScan ///< a loop that only the content stops
  };
  Why why = Why::PastCheck;
  ir::SourceLocation read;  ///< the access past the checked bytes
  ir::SourceLocation check; ///< the check it goes by
  std::string pointer;      ///< as the access names it
  long long checked = 0;    ///< bytes from there the check covers
  long long needed = 0;     ///< bytes from there the access takes
};

/// Function (declId) → bytes it always reads through its pointer parameter.
using ReadSizes = std::map<int, long long>;
ReadSizes readSizes(const std::vector<ir::Node*>& functions);

/// The reads of `function` past every check made of their pointer. Nothing
/// is said of a pointer some check of which has an unknown extent.
std::vector<ShortCheck> readsPastChecks(const ir::Node& function, const ReadSizes& helpers);

} // namespace kagami::checkers
