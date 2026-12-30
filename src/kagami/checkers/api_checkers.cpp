// src/kagami/checkers/api_checkers.cpp — registration of the T-93 checkers.

#include "checkers/api_checkers.h"

namespace kagami::checkers {

bool addApiCheckers(analysis::CheckerRegistry& registry) {
  bool ok = addReturnValueCheckers(registry);
  ok = addDangerousApiCheckers(registry) && ok;
  ok = addCryptoSecretCheckers(registry) && ok;
  ok = addPointerMisuseCheckers(registry) && ok;
  ok = addCallArgumentCheckers(registry) && ok;
  ok = addExceptionCheckers(registry) && ok;
  return ok;
}

} // namespace kagami::checkers
