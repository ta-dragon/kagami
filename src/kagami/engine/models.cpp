// src/kagami/engine/models.cpp

#include "engine/models.h"

#include <initializer_list>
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
  for (const char* n : {"fopen", "_wfopen", "fdopen", "_wfdopen", "tmpfile"})
    m[n] = allocator(Family::File);
  for (const char* n : {"popen", "_popen", "_wpopen"})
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
  for (const char* n : {"abs", "labs", "llabs", "sqrt", "sqrtf", "sqrtl"}) {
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
  // Wide-character, BSD, POSIX and formatting relatives of the above.
  for (const char* n : {"strnlen", "wcsnlen", "wcschr", "wcsrchr", "wcsstr"}) {
    m[n].keepsArguments = false;
    m[n].pure = true;
    m[n].readsArguments = true;
  }
  for (const char* n : {"putws", "_putws", "fputws"}) {
    m[n].keepsArguments = false;
    m[n].pure = true;
  }
  for (const char* n : {"stpcpy", "stpncpy", "strlcpy", "strlcat", "bcopy", "bzero"}) {
    m[n].keepsArguments = false;
    m[n].readsArguments = true;
  }
  for (const char* n : {"vsprintf", "vsnprintf", "vswprintf", "_snprintf", "_snwprintf", "fgetws",
                        "wscanf", "swscanf", "fwscanf"})
    m[n].keepsArguments = false;
  m["gets"].keepsArguments = false;
  m["gets"].returnsFirst = true;
  m["gets"].mayReturnNull = true;
  m["fgetws"].returnsFirst = true;
  m["fgetws"].mayReturnNull = true;
  m["fgetws"].stream = 2;

  // strtok and bsearch keep or call back what they are given: unknown code.
  for (const char* n : {"getenv", "strchr", "strrchr", "strstr", "strpbrk", "memchr", "strtok",
                        "strtok_r", "bsearch", "localtime", "gmtime", "fgets", "readdir", "wcschr",
                        "wcsrchr", "wcsstr", "wcspbrk", "wcstok", "wmemchr"})
    m[n].mayReturnNull = true;
  return m;
}

std::map<std::string, TransferModel> buildTransfers() {
  std::map<std::string, TransferModel> m;
  const auto add = [&](std::initializer_list<const char*> names, TransferModel t) {
    for (const char* n : names)
      m[n] = t;
  };
  using T = Transfer;
  //                  dst src count times wide
  add({"memcpy", "memmove", "__builtin_memcpy", "__builtin_memmove"}, {T::Copy, 0, 1, 2});
  add({"wmemcpy", "wmemmove"}, {T::Copy, 0, 1, 2, -1, true});
  add({"bcopy"}, {T::Copy, 1, 0, 2});
  add({"memset", "__builtin_memset"}, {T::Fill, 0, 1, 2});
  add({"wmemset"}, {T::Fill, 0, 1, 2, -1, true});
  add({"bzero"}, {T::Fill, 0, -1, 1});
  add({"memcmp"}, {T::Compare, 0, 1, 2});
  add({"wmemcmp"}, {T::Compare, 0, 1, 2, -1, true});
  add({"strcpy", "stpcpy", "__builtin_strcpy", "lstrcpyA"}, {T::StrCopy, 0, 1});
  add({"wcscpy", "lstrcpyW"}, {T::StrCopy, 0, 1, -1, -1, true});
  add({"strncpy", "stpncpy", "__builtin_strncpy"}, {T::StrNCopy, 0, 1, 2});
  add({"wcsncpy"}, {T::StrNCopy, 0, 1, 2, -1, true});
  add({"strcat", "__builtin_strcat", "lstrcatA"}, {T::StrCat, 0, 1});
  add({"lstrcatW"}, {T::StrCat, 0, 1, -1, -1, true});
  add({"wcscat"}, {T::StrCat, 0, 1, -1, -1, true});
  add({"strncat"}, {T::StrNCat, 0, 1, 2});
  add({"wcsncat"}, {T::StrNCat, 0, 1, 2, -1, true});
  add({"strlcpy"}, {T::StrLCopy, 0, 1, 2});
  add({"strlcat"}, {T::StrLCat, 0, 1, 2});
  add({"sprintf"}, {T::Format, 0, 1});
  add({"snprintf", "_snprintf", "__builtin_snprintf"}, {T::FormatN, 0, 2, 1});
  add({"vsnprintf"}, {T::FormatN, 0, -1, 1});
  add({"swprintf", "_snwprintf"}, {T::FormatN, 0, 2, 1, -1, true});
  add({"vswprintf"}, {T::FormatN, 0, -1, 1, -1, true});
  add({"gets"}, {T::Gets, 0});
  add({"fgets"}, {T::Line, 0, -1, 1});
  add({"fgetws"}, {T::Line, 0, -1, 1, -1, true});
  add({"read", "recv", "recvfrom", "pread"}, {T::Read, 1, -1, 2});
  add({"write", "send", "sendto", "pwrite"}, {T::Write, -1, 1, 2});
  add({"fread"}, {T::ReadItems, 0, -1, 1, 2});
  add({"fwrite"}, {T::WriteItems, -1, 0, 1, 2});
  add({"scanf"}, {T::Scan, -1, 0});
  add({"fscanf", "sscanf"}, {T::Scan, -1, 1});
  add({"wscanf"}, {T::Scan, -1, 0, -1, -1, true});
  add({"fwscanf", "swscanf"}, {T::Scan, -1, 1, -1, -1, true});
  add({"strlen", "__builtin_strlen"}, {T::Length, -1, 0});
  add({"wcslen"}, {T::Length, -1, 0, -1, -1, true});
  add({"puts", "fputs", "atoi", "atol", "atoll", "atof", "strtol", "strtoul", "strtoll", "strtoull",
       "strtod", "strchr", "strrchr", "getenv", "system"},
      {T::Strings, -1, 0});
  add({"strcmp", "strstr", "strcasecmp", "strpbrk"}, {T::Strings, 1, 0});
  add({"wcscmp", "wcsstr"}, {T::Strings, 1, 0, -1, -1, true});
  add({"putws", "_putws", "fputws", "wcschr", "wcsrchr"}, {T::Strings, -1, 0, -1, -1, true});
  add({"printf"}, {T::Print, -1, 0});
  add({"fprintf"}, {T::Print, -1, 1});
  add({"wprintf"}, {T::Print, -1, 0, -1, -1, true});
  add({"fwprintf"}, {T::Print, -1, 1, -1, -1, true});
  add({"strdup", "_strdup"}, {T::Duplicate, -1, 0});
  add({"wcsdup"}, {T::Duplicate, -1, 0, -1, -1, true});
  return m;
}

} // namespace

const TransferModel* findTransfer(const std::string& name) {
  static const std::map<std::string, TransferModel> transfers = buildTransfers();
  const auto it = transfers.find(name);
  return it == transfers.end() ? nullptr : &it->second;
}

unsigned requiredPointers(const std::string& name) {
  static const std::map<std::string, unsigned> required = [] {
    std::map<std::string, unsigned> m;
    const auto add = [&](std::initializer_list<const char*> names, unsigned arguments) {
      for (const char* n : names)
        m[n] = arguments;
    };
    constexpr unsigned first = 1, second = 2, third = 4, fourth = 8;
    add({"asctime", "atoll", "ctime", "gmtime", "localtime", "mktime", "puts", "printf", "strtod",
         "strtof", "strtoimax", "strtol", "strtold", "strtoll", "strtoul", "strtoull", "strtoumax",
         "timegm", "fputs"},
        first);
    add({"asctime_r", "ctime_r", "fopen", "gmtime_r", "localtime_r", "sscanf", "strcasecmp",
         "strcoll", "strcspn", "strncasecmp", "strspn"},
        first | second);
    add({"fprintf", "inet_ntop", "strxfrm"}, second);
    add({"inet_pton"}, second | third);
    add({"strptime"}, first | second | third);
    // The buffer may be null when no room is given.
    add({"strftime", "wcsftime"}, third | fourth);
    return m;
  }();
  const auto it = required.find(name);
  return it == required.end() ? 0 : it->second;
}

int boundingArgument(const std::string& name) {
  static const std::map<std::string, int> bounds = {
      {"memcpy", 2},  {"memmove", 2},  {"memset", 2},  {"memcmp", 2},  {"memchr", 2},
      {"wmemcpy", 2}, {"wmemmove", 2}, {"wmemset", 2}, {"wmemcmp", 2}, {"wmemchr", 2},
      {"strncpy", 2}, {"stpncpy", 2},  {"strncmp", 2}, {"strncat", 2}, {"wcsncpy", 2},
      {"wcsncmp", 2}, {"wcsncat", 2},  {"strlcpy", 2}, {"strlcat", 2}, {"bcopy", 2},
      {"bzero", 1},   {"strnlen", 1},  {"wcsnlen", 1}, {"strndup", 1}};
  const auto it = bounds.find(name);
  return it == bounds.end() ? -1 : it->second;
}

const FunctionModel* findModel(const std::string& name) {
  static const std::map<std::string, FunctionModel> models = buildModels();
  const auto it = models.find(name);
  return it == models.end() ? nullptr : &it->second;
}

} // namespace kagami::engine
