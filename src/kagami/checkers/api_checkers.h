// src/kagami/checkers/api_checkers.h — the checkers of impl 0003 T-93:
// API misuse and insecure settings (spec 03 §2.7, §2.9, §2.11, §2.12).

#pragma once

#include "analysis/checker.h"

namespace kagami::checkers {

/// Register all of them, in a fixed order. False when an id is taken.
bool addApiCheckers(analysis::CheckerRegistry& registry);

bool addReturnValueCheckers(analysis::CheckerRegistry& registry);
bool addDangerousApiCheckers(analysis::CheckerRegistry& registry);
bool addCryptoSecretCheckers(analysis::CheckerRegistry& registry);
bool addPointerMisuseCheckers(analysis::CheckerRegistry& registry);
bool addCallArgumentCheckers(analysis::CheckerRegistry& registry);
bool addExceptionCheckers(analysis::CheckerRegistry& registry);

} // namespace kagami::checkers
