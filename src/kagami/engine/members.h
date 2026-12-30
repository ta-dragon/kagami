// src/kagami/engine/members.h — what the code of a translation unit says about
// record members (T-96): `s->buf = malloc(n * sizeof *s->buf); s->cap = n;`
// makes `cap` the number of elements `buf` points to, wherever it is used.

#pragma once

#include "ir/ir.h"

#include <map>
#include <string>
#include <vector>

namespace kagami::engine {

class Members {
 public:
  struct Size {
    const ir::Node* count = nullptr; ///< a MemberRef of the member holding the number
    long long element = 0;           ///< bytes per element
    long long extra = 0;             ///< the block holds `count + extra` elements
    std::string from;                ///< where the pairing was seen, for messages
  };

  explicit Members(const std::vector<ir::Node*>& functions);

  /// How large the block a pointer member (by its declId) points to is, or
  /// null when the code does not keep that with another member.
  const Size* sizeOf(int pointer) const;

 private:
  std::map<int, Size> sizes_;
};

} // namespace kagami::engine
