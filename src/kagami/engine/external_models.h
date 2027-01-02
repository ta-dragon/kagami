// src/kagami/engine/external_models.h — functions whose body is not in the
// project: widely used libraries, and what a configuration file names (T-95).

#pragma once

#include "engine/models.h"
#include "ir/ir.h"

#include <map>
#include <string>
#include <string_view>

namespace kagami::engine {

/// What a configuration says about a project's own functions.
struct UserModels {
  std::map<std::string, FunctionModel> functions;
};

/// Reads the lines of a configuration (docs/user/models.md) into `out`:
///
///     alloc    NAME [FAMILY] [nonnull] [size=N] [count=N]
///     realloc  NAME [nonnull]
///     free     NAME [FAMILY] [arg=N]
///     freep    NAME [FAMILY] [arg=N]    # releases *argument and nulls it
///     noreturn NAME
///     nonnull  NAME                     # the result is never null
///     nullable NAME                     # the result may be null
///     takes    NAME                     # owns what it is given, const or not
///     keep     NAME                     # nothing is known: overrides the tables
///
/// FAMILY: malloc (default), new, newarray, file, pipe, descriptor, directory.
/// Arguments are counted from 1. Returns an empty string, or what is wrong.
std::string parseModels(std::string_view text, UserModels& out);

/// The model of a function that has no body in the project: the user's
/// entry, else the library table's. nullptr when neither knows the name.
const FunctionModel* findExternalModel(const std::string& name, const UserModels* user);

/// A function known only by its declaration that releases its argument: the
/// release of an allocator of the unit, `void P_free(void*)` (or `(void*, file,
/// line)`) next to a `P_malloc`, `P_alloc`, `P_realloc`, `P_strdup`, ... that
/// returns a pointer. The name and `void*` alone do not say it: a function may
/// free only what a structure holds (`x_options_free(void*)`). Neither does
/// `x_free(T*)`, which often releases only the members of `T`.
const FunctionModel* releaseByDeclaration(const std::string& name, const ir::Type* type,
                                          const ir::TranslationUnit& unit);

/// The counterpart: `void* P_malloc(size_t)`, `P_calloc`, `P_realloc`,
/// `P_strdup`, ... next to a `P_free` that releaseByDeclaration takes. The
/// block may be null unless `nonNull` (no caller of the unit tests for it).
const FunctionModel* allocatorByDeclaration(const std::string& name, const ir::Type* type,
                                            const ir::TranslationUnit& unit, bool nonNull);

} // namespace kagami::engine
