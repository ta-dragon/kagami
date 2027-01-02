// src/kagami/checkers/engine_log.h — what the path engine could and could not
// decide, per function and line (T-106, `analyze --engine-log`).
//
// A missed defect has a cause: the function was not explored to its end, the
// line was never reached, or the size, position or origin of a value was not
// known there. The log says which, for every line, so that causes are counted
// instead of guessed.

#pragma once

#include "analysis/driver.h"

#include <iosfwd>
#include <memory>

namespace kagami::checkers {

/// One JSON object per explored function is written to `out`, which must
/// outlive the observers. They may be used from several threads.
analysis::ObserverFactory engineLog(std::ostream& out);

} // namespace kagami::checkers
