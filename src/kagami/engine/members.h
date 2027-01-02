// src/kagami/engine/members.h — what the code of a translation unit says about
// record members (T-96): `s->buf = malloc(n * sizeof *s->buf); s->cap = n;`
// makes `cap` the number of elements `buf` points to, wherever it is used.

#pragma once

#include "ir/ir.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace kagami::engine {

class LinkIndex;

/// The bits of one value the name of a reading function says it reads
/// (`read_u16`, `rb32`); 0 when it says none (taint.cpp).
int readerWidth(const std::string& name);

/// What the unit says of a member or variable that an array of fixed size may
/// be indexed up to (T-103).
struct IndexFact {
  long long read = -1; ///< largest value a read may set it to; -1: none seen
  unsigned readAt = 0; ///< line of that read
  bool tested = false; ///< compared with something that may bound it
  /// `i < n && i < K`: the sizes `K` loops bounded by it stop at, and where.
  std::map<long long, unsigned> clamped;
};

/// By declId of the member or variable (locals included).
std::map<int, IndexFact> indexFacts(const ir::TranslationUnit& tu,
                                    const std::vector<ir::Node*>& functions);

/// What `functions` write of records: member names, and "*record" where a
/// whole record is filled with bytes from elsewhere.
std::set<std::string> memberWrites(const std::vector<ir::Node*>& functions);

/// The pairings of one unit. No other unit writes either member, as far as
/// `link` shows; in a library, writes the code does not show are not seen, so
/// what rests on a pairing is what the code means, not a proof.
class Members {
 public:
  struct Size {
    const ir::Node* count = nullptr; ///< a MemberRef of the member holding the number
    long long element = 0;           ///< bytes per element
    long long extra = 0;             ///< the block holds `count + extra` elements
    std::string from;                ///< where the pairing was seen, for messages
  };

  explicit Members(const std::vector<ir::Node*>& functions, const LinkIndex* link = nullptr,
                   size_t unit = 0);

  /// The member names the pairings of `functions` rest on, proven or not.
  static std::set<std::string> paired(const std::vector<ir::Node*>& functions);

  /// How large the block a pointer member (by its declId) points to is, or
  /// null when the code does not keep that with another member.
  const Size* sizeOf(int pointer) const;
  /// The member holds the number of elements of some pointer member.
  bool counts(int member) const;

 private:
  std::map<int, Size> sizes_;
  std::map<int, std::pair<std::string, std::string>> names_; ///< pointer and count member
};

} // namespace kagami::engine
