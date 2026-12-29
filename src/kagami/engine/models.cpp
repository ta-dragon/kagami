// src/kagami/engine/models.cpp

#include "engine/models.h"

#include <map>
#include <utility>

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
  for (const char* n : {"malloc", "calloc", "aligned_alloc", "strdup", "_strdup", "strndup"})
    m[n] = allocator(Family::Malloc);
  m["strdup"].readsArguments = m["_strdup"].readsArguments = m["strndup"].readsArguments = true;
  for (const char* n : {"fopen", "fdopen", "tmpfile"})
    m[n] = allocator(Family::File);
  for (const char* n : {"popen", "_popen"})
    m[n] = allocator(Family::Pipe);
  m["opendir"] = allocator(Family::Directory);
  m["mmap"] = allocator(Family::Mapping);
  for (const char* n : {"alloca", "__builtin_alloca", "_alloca"})
    m[n] = allocator(Family::Stack);
  for (const char* n : {"open", "_open", "openat", "creat", "socket", "accept", "accept4", "dup"}) {
    m[n] = allocator(Family::Descriptor);
    m[n].handle = true;
  }
  for (const char* n : {"close", "_close"}) {
    m[n] = releaser(Family::Descriptor);
    m[n].handle = true;
  }
  m["free"] = releaser(Family::Malloc);
  m["fclose"] = releaser(Family::File);
  m["pclose"] = m["_pclose"] = releaser(Family::Pipe);
  m["closedir"] = releaser(Family::Directory);
  m["munmap"] = releaser(Family::Mapping);
  m["realloc"].reallocates = true;
  m["realloc"].keepsArguments = false;

  for (const char* n :
       {"exit", "abort", "_Exit", "_exit", "longjmp", "quick_exit", "__assert_fail", "_wassert"})
    m[n].noReturn = true;

  // Read their arguments and write nothing the caller can see.
  for (const char* n : {"strlen", "strcmp", "strncmp", "memcmp", "strchr", "strrchr", "strstr",
                        "strpbrk", "memchr", "getenv", "atoi", "atol", "atof"}) {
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

  // Descriptors are used, not kept: passing one on does not hand it over.
  for (const char* n : {"bind", "listen", "connect", "setsockopt", "getsockopt", "shutdown",
                        "sendto", "recvfrom", "lseek", "fstat", "fsync", "ftruncate", "fcntl",
                        "ioctl", "flock", "pread", "pwrite", "dup2"}) {
    m[n].keepsArguments = false;
    m[n].usesHandle = true;
  }
  for (const char* n : {"read", "write", "send", "recv", "accept", "accept4", "dup"})
    m[n].usesHandle = true;

  // The wide string functions behave like the narrow ones.
  for (const char* n : {"wcslen", "wcscmp", "wcsncmp", "wmemcmp"})
    m[n] = m["strcmp"];
  for (const char* n : {"wmemset", "wmemcpy", "wmemmove", "wcscpy", "wcsncpy", "wcscat", "wcsncat"})
    m[n] = m["strcpy"];
  m["wcsdup"] = m["_wcsdup"] = m["strdup"];
  for (const char* n : {"wprintf", "fwprintf"})
    m[n] = m["printf"];
  m["swprintf"] = m["snprintf"];

  // Streams are used, not kept.
  for (const auto& [n, argument] : {std::pair<const char*, int>{"fgetc", 0},
                                    {"getc", 0},
                                    {"fgets", 2},
                                    {"fputc", 1},
                                    {"putc", 1},
                                    {"fputs", 1},
                                    {"fread", 3},
                                    {"fwrite", 3},
                                    {"fprintf", 0},
                                    {"fscanf", 0},
                                    {"fseek", 0},
                                    {"ftell", 0},
                                    {"rewind", 0},
                                    {"ferror", 0},
                                    {"feof", 0},
                                    {"fileno", 0},
                                    {"ungetc", 1},
                                    {"clearerr", 0},
                                    {"readdir", 0}}) {
    m[n].keepsArguments = false;
    m[n].stream = argument;
  }
  // strtok and bsearch keep or call back what they are given: unknown code.
  for (const char* n : {"getenv", "strchr", "strrchr", "strstr", "strpbrk", "memchr", "strtok",
                        "strtok_r", "bsearch", "localtime", "gmtime", "fgets", "readdir"})
    m[n].mayReturnNull = true;
  return m;
}

} // namespace

const FunctionModel* findModel(const std::string& name) {
  static const std::map<std::string, FunctionModel> models = buildModels();
  const auto it = models.find(name);
  return it == models.end() ? nullptr : &it->second;
}

} // namespace kagami::engine
