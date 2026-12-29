// src/kagami/checkers/null_arith.h — KGM-NUL-004 NULL_ARITH.
//
// Spec trace: docs/spec/03-checkers.md (null category); docs/review/0001 R07.
//
// Arithmetic on a pointer that is null on the path reaching it: p + n, p - n,
// p - q, ++, --, +=, -= (a zero amount excluded), and the address of a member
// or element of it (&p->m, &p[i]). Dereferences are FORWARD_NULL's. Only
// pointer types count; integers that are zero are not null.

#pragma once

#include "checkers/path_checker.h"

namespace kagami::checkers {

class NullArithChecker final : public PathChecker {
 public:
  NullArithChecker();
  void onPointerArith(engine::Context& context, const engine::PointerArithEvent& event) override;
};

} // namespace kagami::checkers
