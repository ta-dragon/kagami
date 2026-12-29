// src/kagami/engine/models.cpp

#include "engine/models.h"

#include <map>

namespace kagami::engine {

namespace {

FunctionModel allocator(Family f) {
  FunctionModel m;
  m.allocates = f;
  m.keepsArguments = false;
  return m;
}

FunctionModel releaser(Family f) {
  FunctionModel m;
  m.releases = f;
  m.keepsArguments = false;
  return m;
}

std::map<std::string, FunctionModel> buildModels() {
  std::map<std::string, FunctionModel> m;
  for (const char* n : {"malloc", "calloc", "strdup", "_strdup", "strndup"})
    m[n] = allocator(Family::Malloc);
  m["strdup"].readsArguments = m["_strdup"].readsArguments = m["strndup"].readsArguments = true;
  for (const char* n : {"fopen", "fdopen", "tmpfile", "popen", "_popen"})
    m[n] = allocator(Family::File);
  m["free"] = releaser(Family::Malloc);
  for (const char* n : {"fclose", "pclose", "_pclose"})
    m[n] = releaser(Family::File);
  m["realloc"].reallocates = true;
  m["realloc"].keepsArguments = false;

  for (const char* n :
       {"exit", "abort", "_Exit", "_exit", "longjmp", "quick_exit", "__assert_fail", "_wassert"})
    m[n].noReturn = true;

  // Read their arguments and write nothing the caller can see.
  for (const char* n : {"strlen", "strcmp", "strncmp", "memcmp", "strchr", "strrchr", "strstr",
                        "atoi", "atol", "atof"}) {
    m[n].keepsArguments = false;
    m[n].pure = true;
    m[n].readsArguments = true;
  }
  // Output only: arguments are not retained.
  for (const char* n : {"printf", "fprintf", "puts", "fputs", "fputc", "putc", "putchar", "fwrite",
                        "write", "send", "fflush", "fseek", "ftell", "ferror", "feof", "perror"}) {
    m[n].keepsArguments = false;
    m[n].pure = true;
  }
  for (const char* n : {"abs", "labs", "llabs"}) {
    m[n].keepsArguments = false;
    m[n].pure = true;
  }
  // Write through their pointer arguments, retain none.
  for (const char* n : {"memset", "memcpy", "memmove", "strcpy", "strncpy", "strcat", "strncat"}) {
    m[n].keepsArguments = false;
    m[n].returnsFirst = true;
    m[n].readsArguments = true;
  }
  for (const char* n : {"sprintf", "snprintf", "fread", "fgets", "scanf", "sscanf", "fscanf",
                        "read", "recv", "strtol", "strtoul", "strtod"})
    m[n].keepsArguments = false;
  m["fgets"].returnsFirst = true;
  return m;
}

} // namespace

const FunctionModel* findModel(const std::string& name) {
  static const std::map<std::string, FunctionModel> models = buildModels();
  const auto it = models.find(name);
  return it == models.end() ? nullptr : &it->second;
}

} // namespace kagami::engine
