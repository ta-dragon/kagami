// src/kagami/engine/models.h — behaviour of library functions (spec 02 §3.7).

#pragma once

#include <string>

namespace kagami::engine {

/// Which deallocator an object needs.
enum class Family {
  None,
  Malloc,
  New,
  NewArray,
  File,       ///< fopen: fclose
  Pipe,       ///< popen: pclose
  Descriptor, ///< open, socket: close
  Directory,  ///< opendir: closedir
  Mapping,    ///< mmap: munmap
  Stack,      ///< alloca: nothing
};

/// Handed out by the system rather than the memory allocator.
inline bool isResource(Family f) {
  return f == Family::File || f == Family::Pipe || f == Family::Descriptor ||
         f == Family::Directory || f == Family::Mapping;
}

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
  bool usesHandle = false;     ///< the first argument is a descriptor in use
  int stream = -1;             ///< argument that must be a valid stream
  // What external_models.h adds (T-95).
  bool neverNull = false;       ///< the result is never null
  bool takesArguments = false;  ///< owns what it is given, const or not
  bool releasesPointee = false; ///< releases `*argument` and nulls it
  int releasedArg = 0;          ///< which argument is released
  int sizeArg = -1;             ///< allocation of `size` (* `count`) bytes
  int countArg = -1;
  /// Taken for a release from the declaration alone (external_models.h): only
  /// what may be a heap block is released, by whatever made it.
  bool releasesByName = false;
  /// An allocator known from the declaration alone: the block has an owner, and
  /// nothing is claimed of whether it can be null.
  bool ownershipOnly = false;
};

/// nullptr for a function the engine knows nothing about.
const FunctionModel* findModel(const std::string& name);

/// The arguments a function of the C or POSIX library reads through, which its
/// model does not already say: bit `i` for argument `i`.
unsigned requiredPointers(const std::string& name);

/// The argument of a function of the C library which says how much of its
/// pointer arguments it touches (`memcpy`: the third), -1 when none does. A
/// null pointer is harmless where that is 0.
int boundingArgument(const std::string& name);

/// Which memory a library call reads and writes, and how much of it.
enum class Transfer {
  Copy,       ///< memcpy: writes and reads `count`
  Fill,       ///< memset: writes `count` of `src` (bzero: zeros)
  Compare,    ///< memcmp: reads `count` of both
  StrCopy,    ///< strcpy: writes the string `src` and its terminator
  StrNCopy,   ///< strncpy: writes exactly `count`, reads at most that
  StrCat,     ///< strcat: appends the string `src`
  StrNCat,    ///< strncat: appends at most `count` of it
  StrLCopy,   ///< strlcpy: writes at most `count`
  StrLCat,    ///< strlcat: appends within `count` in all
  Format,     ///< sprintf: `src` is the format
  FormatN,    ///< snprintf: writes at most `count`
  Gets,       ///< no bound at all
  Line,       ///< fgets: writes at most `count`
  Read,       ///< read, recv: writes at most `count`
  Write,      ///< write, send: reads `count`
  ReadItems,  ///< fread: writes at most `count` * `times`
  WriteItems, ///< fwrite: reads `count` * `times`
  Scan,       ///< scanf: `src` is the format
  Length,     ///< strlen: reads the string `src`
  Strings,    ///< reads the strings `src` and `dst`
  Print,      ///< printf: `src` is the format
  Duplicate,  ///< strdup: copies the string `src`
};

struct TransferModel {
  Transfer op = Transfer::Copy;
  int dst = -1, src = -1, count = -1, times = -1; ///< argument indices
  bool wide = false;                              ///< characters are wchar_t: `count` counts them
};

/// nullptr for a function that transfers nothing known.
const TransferModel* findTransfer(const std::string& name);

} // namespace kagami::engine
