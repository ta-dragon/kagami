// src/kagami/engine/models.h — behaviour of library functions (spec 02 §3.7).

#pragma once

#include <string>

namespace kagami::engine {

/// Which deallocator an object needs.
enum class Family { None, Malloc, New, NewArray, File };

struct FunctionModel {
  Family allocates = Family::None; ///< returns a new object (may be null)
  Family releases = Family::None;  ///< releases its first argument
  bool reallocates = false;        ///< realloc(p, n)
  bool noReturn = false;
  bool keepsArguments = true;  ///< may retain (capture) pointer arguments
  bool pure = false;           ///< writes no memory
  bool returnsFirst = false;   ///< result aliases the first argument
  bool readsArguments = false; ///< dereferences its pointer arguments
  bool mayReturnNull = false;  ///< the result may be null (allocations: always)
  bool handle = false;         ///< works on an integer descriptor (open, close)
  int stream = -1;             ///< argument that must be a valid stream
};

/// nullptr for a function the engine knows nothing about.
const FunctionModel* findModel(const std::string& name);

} // namespace kagami::engine
