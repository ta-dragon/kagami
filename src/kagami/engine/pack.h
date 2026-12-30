// src/kagami/engine/pack.h — IR subtrees as bytes (T-89).
//
// A function or variable of one translation unit is kept so that another unit
// can run it after its own tree is gone. The bytes hold nothing that is unique
// to a unit (node ids, declIds, type pointers): declarations are named by how
// another unit can find them, so equal source gives equal bytes.

#pragma once

#include "ir/ir.h"

#include <functional>
#include <set>
#include <string>

namespace kagami::engine {

/// How packed code refers to a declaration.
struct PackedDecl {
  enum class Kind {
    Local,    ///< declared inside the packed node
    External, ///< `name` is a linkage name, `signature` its canonical type
    Internal, ///< `name` is a linkage name of the unit it was packed from
    Field,    ///< `name` is "record.field"
  };
  Kind kind = Kind::Local;
  std::string name, signature;
};

/// `node` of `tu` as bytes. `internals` collects the names of the unit's own
/// internal functions and variables it refers to.
std::string packNode(const ir::TranslationUnit& tu, const ir::Node& node,
                     std::set<std::string>& internals);

/// Build the packed node in `arena`. `declare` gives the declId of each
/// declaration; it is asked once per declaration.
ir::Node* unpackNode(const std::string& code, ir::Arena& arena,
                     const std::function<int(const PackedDecl&)>& declare);

} // namespace kagami::engine
