// src/kagami/engine/taint.cpp — taint on the path engine: where data enters the
// program (table-driven sources), how it moves, and what conditions of a path
// say about it. The checkers decide what tainted data must not reach.

#include "engine/engine_impl.h"
#include "engine/external_models.h"
#include "engine/members.h"
#include "engine/models.h"
#include "engine/wrappers.h"

#include <algorithm>
#include <cctype>
#include <regex>
#include <string_view>

namespace kagami::engine {

using K = ir::Node::Kind;

namespace {

// ---------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------

using Names = std::set<std::string_view>;

/// The result points to text from outside.
const Names kTextResults{"getenv",          "secure_getenv",   "_wgetenv", "readline", "getlogin",
                         "GetCommandLineA", "GetCommandLineW", "getpass",  "ttyname"};
/// The result is one input character (or -1).
const Names kCharResults{"getchar",      "getc",   "fgetc", "getwchar", "getwc",
                         "fgetwc",       "_getch", "getch", "_getwch",  "getchar_unlocked",
                         "getc_unlocked"};
/// The result is any value of the range of rand().
const Names kRandomResults{"rand", "random", "lrand48", "mrand48", "rand_r"};

// Which arguments a library call reads and writes is described once, in
// engine/models.h (findTransfer); the tables below add only what it does not
// describe.

/// A buffer argument is filled with input. `size`/`count`: arguments bounding
/// how much (-1: none).
struct BufferSource {
  int out, size, count;
  bool terminated; ///< the size includes the terminating NUL
};
struct NamedSource {
  std::string_view name;
  BufferSource source;
};
constexpr NamedSource kMoreBufferSources[] = {
    {"gets_s", {0, 1, -1, true}},
    {"_getws", {0, -1, -1, false}},
    {"_getws_s", {0, 1, -1, true}},
    {"fread_unlocked", {0, 1, 2, false}},
    {"_read", {1, 2, -1, false}},
    {"recvmsg", {1, -1, -1, false}},
    {"getline", {0, -1, -1, false}},
    {"getdelim", {0, -1, -1, false}},
    {"ReadFile", {1, 2, -1, false}},
    {"ReadConsoleA", {1, 2, -1, false}},
    {"ReadConsoleW", {1, 2, -1, false}},
    {"RegQueryValueExA", {4, -1, -1, false}},
    {"RegQueryValueExW", {4, -1, -1, false}},
    {"RegGetValueA", {5, -1, -1, false}},
    {"RegGetValueW", {5, -1, -1, false}},
    {"GetEnvironmentVariableA", {1, 2, -1, true}},
    {"GetEnvironmentVariableW", {1, 2, -1, true}},
};

std::optional<BufferSource> bufferSource(const std::string& name) {
  if (const TransferModel* t = findTransfer(name)) {
    switch (t->op) {
    case Transfer::Gets:
      return BufferSource{t->dst, -1, -1, false};
    case Transfer::Line:
      return BufferSource{t->dst, t->count, -1, true};
    case Transfer::Read:
      return BufferSource{t->dst, t->count, -1, false};
    case Transfer::ReadItems:
      return BufferSource{t->dst, t->count, t->times, false};
    default:
      return std::nullopt;
    }
  }
  for (const NamedSource& s : kMoreBufferSources) {
    if (s.name == name)
      return s.source;
  }
  return std::nullopt;
}

/// scanf and relatives: every argument after the format receives input.
struct ScanSource {
  int format;
  int input; ///< only when this argument is tainted (-1: always)
};
struct NamedScan {
  std::string_view name;
  ScanSource scan;
};
constexpr NamedScan kMoreScanSources[] = {
    {"scanf_s", {0, -1}},   {"wscanf_s", {0, -1}}, {"fscanf_s", {1, -1}},
    {"fwscanf_s", {1, -1}}, {"sscanf_s", {1, 0}},  {"swscanf_s", {1, 0}},
    {"_tscanf", {0, -1}},   {"_ftscanf", {1, -1}}, {"_stscanf", {1, 0}},
};

std::optional<ScanSource> scanSource(const std::string& name) {
  if (const TransferModel* t = findTransfer(name)) {
    if (t->op != Transfer::Scan)
      return std::nullopt;
    const bool ofText = name == "sscanf" || name == "swscanf";
    return ScanSource{t->src, ofText ? 0 : -1};
  }
  for (const NamedScan& s : kMoreScanSources) {
    if (s.name == name)
      return s.scan;
  }
  return std::nullopt;
}

/// String and memory copies.
struct Copy {
  int dst, src;
  bool append;
};
struct NamedCopy {
  std::string_view name;
  Copy copy;
};
constexpr NamedCopy kMoreCopies[] = {
    {"mempcpy", {0, 1, false}},  {"_mbscpy", {0, 1, false}},   {"strcpy_s", {0, 2, false}},
    {"wcscpy_s", {0, 2, false}}, {"strncpy_s", {0, 2, false}}, {"wcsncpy_s", {0, 2, false}},
    {"memcpy_s", {0, 2, false}}, {"memmove_s", {0, 2, false}}, {"_mbscat", {0, 1, true}},
    {"strcat_s", {0, 2, true}},  {"wcscat_s", {0, 2, true}},   {"strncat_s", {0, 2, true}},
    {"wcsncat_s", {0, 2, true}},
};

std::optional<Copy> copyOf(const std::string& name) {
  if (const TransferModel* t = findTransfer(name)) {
    switch (t->op) {
    case Transfer::Copy:
    case Transfer::StrCopy:
    case Transfer::StrNCopy:
    case Transfer::StrLCopy:
      return Copy{t->dst, t->src, false};
    case Transfer::StrCat:
    case Transfer::StrNCat:
    case Transfer::StrLCat:
      return Copy{t->dst, t->src, true};
    default:
      return std::nullopt;
    }
  }
  for (const NamedCopy& c : kMoreCopies) {
    if (c.name == name)
      return c.copy;
  }
  return std::nullopt;
}

/// Formatted output into the memory of argument 0.
const Names kMoreFormatted{"_swprintf",  "sprintf_s",   "swprintf_s",  "_sprintf_s",
                           "wsprintfA",  "wsprintfW",   "asprintf",    "_stprintf",
                           "_sntprintf", "_snprintf_s", "_snwprintf_s"};

bool formatsIntoFirst(const std::string& name) {
  if (const TransferModel* t = findTransfer(name)) // the v- forms: values unseen
    return (t->op == Transfer::Format || t->op == Transfer::FormatN) && t->src >= 0;
  return kMoreFormatted.count(name) != 0;
}

/// The result points into (or copies) the text of argument 0.
const Names kTextOfFirst{"strchr",  "strrchr", "strstr",  "strcasestr", "strpbrk",  "memchr",
                         "wcschr",  "wcsrchr", "wcsstr",  "wcspbrk",    "wmemchr",  "strdup",
                         "_strdup", "strndup", "wcsdup",  "_wcsdup",    "basename", "dirname",
                         "strlwr",  "strupr",  "_strlwr", "_strupr",    "_mbschr",  "_mbsrchr"};
const Names kTokenizers{"strtok", "strtok_r", "strtok_s", "wcstok", "wcstok_s"};
/// The result is a number read from the text of argument 0.
const Names kNumberOfText{"atoi",    "atol",     "atoll",    "atof",    "strtol",  "strtoul",
                          "strtoll", "strtoull", "strtod",   "strtof",  "strtold", "wcstol",
                          "wcstoul", "wcstoll",  "wcstoull", "wcstod",  "_wtoi",   "_wtol",
                          "_wtoll",  "_wtof",    "_atoi64",  "_wtoi64", "stoi",    "stol",
                          "stoll",   "stoul",    "stoull",   "stof",    "stod",    "atoq"};
/// The result is the value of argument 0, transformed.
const Names kValueOfFirst{"abs",
                          "labs",
                          "llabs",
                          "imaxabs",
                          "_abs64",
                          "fabs",
                          "fabsf",
                          "fabsl",
                          "toupper",
                          "tolower",
                          "towupper",
                          "towlower",
                          "htons",
                          "htonl",
                          "ntohs",
                          "ntohl",
                          "__builtin_bswap16",
                          "__builtin_bswap32"};
/// Read their arguments without writing them (and are not engine models):
/// the taint of what they are given stays.
const Names kKeeps{"strlen",
                   "wcslen",
                   "strnlen",
                   "strspn",
                   "strcspn",
                   "wcscspn",
                   "wcsspn",
                   "strcasecmp",
                   "strncasecmp",
                   "stricmp",
                   "_stricmp",
                   "strnicmp",
                   "_strnicmp",
                   "wcscmp",
                   "wcsncmp",
                   "_wcsicmp",
                   "_wcsnicmp",
                   "strcoll",
                   "fnmatch",
                   "regexec",
                   "access",
                   "_access",
                   "stat",
                   "lstat",
                   "system",
                   "_wsystem",
                   "popen",
                   "_popen",
                   "_wpopen",
                   "wpopen",
                   "execl",
                   "execlp",
                   "execle",
                   "execv",
                   "execvp",
                   "execve",
                   "execvpe",
                   "_execl",
                   "_execlp",
                   "_execle",
                   "_execv",
                   "_execvp",
                   "_execve",
                   "_execvpe",
                   "_wexecl",
                   "_wexecv",
                   "_wexecvp",
                   "_wexeclp",
                   "_spawnl",
                   "_spawnlp",
                   "_spawnle",
                   "_spawnv",
                   "_spawnvp",
                   "_spawnve",
                   "_wspawnl",
                   "_wspawnlp",
                   "_wspawnv",
                   "_wspawnvp",
                   "spawnl",
                   "spawnlp",
                   "spawnv",
                   "spawnvp",
                   "posix_spawn",
                   "posix_spawnp",
                   "WinExec",
                   "ShellExecuteA",
                   "ShellExecuteW",
                   "CreateProcessA",
                   "CreateProcessW",
                   "printf",
                   "wprintf",
                   "fprintf",
                   "fwprintf",
                   "vprintf",
                   "vfprintf",
                   "vsprintf",
                   "vsnprintf",
                   "syslog",
                   "vsyslog",
                   "dprintf",
                   "puts",
                   "fputs",
                   "_putws",
                   "fputws",
                   "send",
                   "sendto",
                   "write",
                   "fopen",
                   "_wfopen",
                   "fopen_s",
                   "freopen",
                   "open",
                   "_open",
                   "_wopen",
                   "creat",
                   "openat",
                   "opendir",
                   "unlink",
                   "_unlink",
                   "_wunlink",
                   "remove",
                   "_wremove",
                   "rename",
                   "_wrename",
                   "rmdir",
                   "mkdir",
                   "chdir",
                   "chmod",
                   "setenv",
                   "putenv",
                   "_putenv",
                   "_wputenv",
                   "dlopen",
                   "LoadLibraryA",
                   "LoadLibraryW",
                   "LoadLibraryExA",
                   "LoadLibraryExW",
                   "sethostname",
                   "SetComputerNameA",
                   "SetComputerNameW",
                   "SetEnvironmentVariableA",
                   "SetEnvironmentVariableW",
                   "CreateFileA",
                   "CreateFileW",
                   "DeleteFileA",
                   "DeleteFileW",
                   "sqlite3_exec",
                   "sqlite3_prepare",
                   "sqlite3_prepare_v2",
                   "sqlite3_prepare_v3",
                   "mysql_query",
                   "mysql_real_query",
                   "PQexec",
                   "PQexecParams",
                   "SQLExecDirect",
                   "SQLExecDirectA",
                   "SQLPrepare",
                   "SQLPrepareA",
                   "ldap_search_s",
                   "ldap_search_ext_s",
                   "ldap_search",
                   "ldap_search_ext",
                   "ldap_search_sA",
                   "ldap_search_sW",
                   "ldap_search_ext_sA",
                   "ldap_search_ext_sW",
                   "connect",
                   "bind",
                   "inet_addr",
                   "inet_pton",
                   "gethostbyname",
                   "getaddrinfo"};

// ---------------------------------------------------------------------------
// Readers without a body
// ---------------------------------------------------------------------------

// What a function does whose body is not there is told by its declaration and
// by the words its name is made of, as C code commonly writes them:
// `read_u16(s)`, `rb32(s)`, `get_bits(g, 3)`, `stream_read(s, buf, n)`.

struct ReaderName {
  bool reads = false;   ///< "read" or "recv"
  int width = 0;        ///< bits of one value (0: the name says none)
  bool plain = false;   ///< the value is unsigned
  bool counted = false; ///< an argument says how many bits
};

ReaderName readerName(const std::string& name) {
  std::string low(name.size(), ' ');
  std::transform(name.begin(), name.end(), low.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  for (const char* other :
       {"thread", "spread", "ready", "already", "readonly", "readable", "atomic", "write", "set"}) {
    if (low.find(other) != std::string::npos)
      return {};
  }
  ReaderName out;
  out.reads = low.find("read") != std::string::npos || low.find("recv") != std::string::npos;
  // `read_u16`, `get_be32`, `rl16`, `ReadUInt32`: a verb or an order of bytes,
  // then the width.
  static const std::regex value(
      "(?:(?:read|get|load|fetch|peek)_?(?:unaligned_?)?(u|s|i|uint|int)?_?(?:be|le|b|l)?|"
      "(?:^|_)r(?:b|l|be|le)?|(?:^|_)(?:be|le))_?(8|16|24|32|64)(?:_?(?:be|le))?(?:_t)?(?![0-9a-z]"
      ")");
  static const std::regex bytes("(?:read|get)_?(?:u|s)?_?byte(?![a-z0-9])");
  static const std::regex bits("(?:read|get)_?(?:s|u)?bits|read_?u?int(?![a-z0-9])");
  static const std::regex golomb("(?:ue|se|te)_golomb|golomb_(?:ue|se)");
  std::smatch m;
  if (std::regex_search(low, m, value)) {
    out.width = std::stoi(m[2].str());
    out.plain = m[1].str() != "s" && m[1].str() != "i" && m[1].str() != "int";
  } else if (std::regex_search(low, bytes)) {
    out.width = 8;
    out.plain = true;
  } else if (std::regex_search(low, bits)) {
    out.width = 32;
    out.counted = true;
    out.plain = low.find("sbits") == std::string::npos;
  } else if (std::regex_search(low, golomb)) {
    out.width = 32;
    out.plain = false;
  }
  return out;
}

bool isCharacterType(const ir::Type* t) {
  if (!t)
    return false;
  switch (t->canonicalKind) {
  case ir::Type::Kind::Char:
  case ir::Type::Kind::SChar:
  case ir::Type::Kind::UChar:
  case ir::Type::Kind::WChar:
  case ir::Type::Kind::Char16:
  case ir::Type::Kind::Char32:
    return true;
  default:
    return false;
  }
}

/// The text of the string literal `n` is (or names through casts), quotes off.
std::optional<std::string> literalText(const ir::Node* n) {
  n = strip(n);
  while (n && n->kind == K::Cast && !n->kids.empty())
    n = strip(n->kids.back());
  if (!n || n->kind != K::StringLiteral)
    return std::nullopt;
  const std::string& s = n->stringValue;
  const size_t from = s.find('"'), to = s.rfind('"');
  if (from == std::string::npos || to <= from)
    return std::nullopt;
  return s.substr(from + 1, to - from - 1);
}

struct Conversion {
  char kind = 's';
  unsigned width = 0;
  bool whitelist = false; ///< %[a-z]: only listed characters arrive
};

std::vector<Conversion> conversions(const std::string& format) {
  std::vector<Conversion> out;
  for (size_t i = 0; i + 1 < format.size(); ++i) {
    if (format[i] != '%')
      continue;
    ++i;
    if (format[i] == '%')
      continue;
    const bool skipped = format[i] == '*';
    if (skipped)
      ++i;
    Conversion c;
    for (; i < format.size() && format[i] >= '0' && format[i] <= '9'; ++i)
      c.width = c.width * 10 + static_cast<unsigned>(format[i] - '0');
    while (i < format.size() && std::string_view("hlLqjzt").find(format[i]) != std::string::npos)
      ++i;
    if (format.compare(i, 3, "I64") == 0)
      i += 3;
    if (i >= format.size())
      break;
    c.kind = format[i];
    if (c.kind == '[') {
      c.whitelist = i + 1 < format.size() && format[i + 1] != '^';
      const size_t end = format.find(']', i + (c.whitelist ? 2 : 3));
      i = end == std::string::npos ? format.size() : end;
    }
    if (!skipped)
      out.push_back(c);
  }
  return out;
}

/// The stream an extraction chain reads from: `cin >> a >> b`.
const ir::Node* leftmostStream(const ir::Node* n) {
  for (n = strip(n); n && n->kind == K::Call && n->kids.size() > 1; n = strip(n)) {
    const ir::Node* left = nullptr;
    for (const ir::Node* k : n->kids) {
      const ir::Node* s = strip(k);
      if (s && !(s->kind == K::DeclRef && s->name.rfind("operator", 0) == 0)) {
        left = s;
        break;
      }
    }
    if (!left)
      break;
    n = left;
  }
  return n;
}

bool isInputStream(const ir::Node* n) {
  if (!n || n->kind != K::DeclRef)
    return false;
  if (n->name == "cin" || n->name == "wcin")
    return true;
  return n->type && n->type->spelling.find("ifstream") != std::string::npos;
}

bool isLineEnd(long long c) { return c == 0 || c == '\n' || c == '\r'; }

} // namespace

int readerWidth(const std::string& name) { return readerName(name).width; }

bool isClassTable(const ir::Node* n) {
  n = strip(n);
  if (!n || n->kind != K::Unary || n->kids.empty())
    return false;
  n = strip(n->kids.front());
  if (!n || n->kind != K::Call || n->kids.empty())
    return false;
  const ir::Node* callee = strip(n->kids.front());
  return callee && callee->name == "__ctype_b_loc";
}

std::vector<size_t> unboundedTextOutputs(const CallEvent& event) {
  std::vector<size_t> out;
  const auto scan = scanSource(event.name);
  if (!scan || event.name.ends_with("_s"))
    return out;
  const size_t format = static_cast<size_t>(scan->format);
  if (format + 1 >= event.node->kids.size())
    return out;
  if (const auto text = literalText(event.node->kids[format + 1])) {
    size_t at = format + 1;
    for (const Conversion& c : conversions(*text)) {
      if ((c.kind == 's' || (c.kind == '[' && !c.whitelist)) && !c.width && at < event.args.size())
        out.push_back(at);
      ++at;
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

std::optional<Taint> Engine::valueTaint(const State& st, const Value& v, int depth) const {
  if (!v.isSym() || st.taint.values.empty())
    return std::nullopt;
  if (const Taint* t = st.taint.values.find(v.id))
    return *t;
  const SymInfo& info = u_.sym(v.id);
  // A truth value says nothing an attacker could use.
  if (!info.interned || info.pointer || depth > 8 || info.op == "!" || isComparisonOp(info.op))
    return std::nullopt;
  std::optional<Taint> out;
  for (const Value& a : info.args) {
    if (const auto t = valueTaint(st, a, depth + 1))
      out = out ? mergeTaint(*out, *t) : *t;
  }
  // `x + 5` and `1 << x` are not as narrow as `x`.
  if (out && info.op.rfind("cast", 0) != 0)
    out->bits = 0;
  return out;
}

const Taint* Engine::regionTaint(const State& st, RegionId region) const {
  for (; region; region = u_.get(region).parent) {
    if (const Taint* t = st.taint.text.find(region))
      return t;
  }
  return nullptr;
}

std::optional<Taint> Engine::textTaint(const State& st, const Value& pointer, int depth) const {
  if (st.taint.text.empty() && st.taint.values.empty())
    return std::nullopt;
  const Value v = unmoved(pointer);
  if (v.kind == Value::Kind::Addr || v.kind == Value::Kind::Aggregate) {
    if (const Taint* t = regionTaint(st, v.id))
      return *t;
    return std::nullopt;
  }
  if (!v.isSym())
    return std::nullopt;
  const SymInfo& info = u_.sym(v.id);
  if (!info.pointer) { // an object value: std::string returned by a call
    if (info.type)
      return std::nullopt; // a number
    if (const Taint* t = st.taint.values.find(v.id))
      return *t;
    return std::nullopt;
  }
  if (info.region) {
    if (const Taint* t = regionTaint(st, info.region))
      return *t;
    return std::nullopt;
  }
  if (depth < 4) { // pointer arithmetic
    for (const Value& a : info.args) {
      if (isPointerValue(a))
        return textTaint(st, a, depth + 1);
    }
  }
  return std::nullopt;
}

/// `p + n` points into what `p` points into. (Its region is an unknown element
/// of the whole object, which is more than the array `p` walks.)
Value Engine::unmoved(Value v) const {
  for (int depth = 0; v.isSym() && depth < 4; ++depth) {
    const SymInfo& info = u_.sym(v.id);
    if (!info.pointer || (info.op != "+" && info.op != "-") || info.args.empty() ||
        !isPointerValue(info.args[0]))
      break;
    v = info.args[0];
  }
  return v;
}

/// The object a pointer points into: what a callee given it may fill.
RegionId Engine::textRegion(const Value& pointer) {
  const Value v = unmoved(pointer);
  RegionId r = v.kind == Value::Kind::Aggregate ? v.id : isPointerValue(v) ? targetOf(v) : 0;
  while (r && u_.get(r).kind == RegionKind::Element)
    r = u_.get(r).parent;
  return r;
}

void Engine::taintText(State& st, const Value& v, const Taint& taint) {
  if (const RegionId r = textRegion(v)) {
    // What was known of its members is about the old contents.
    st.taint.text.eraseIf([&](const auto& item) { return u_.within(item.first, r); });
    st.taint.text[r] = taint;
  } else if (v.isSym() && !u_.sym(v.id).pointer)
    st.taint.values[v.id] = taint;
}

void Engine::untaintText(State& st, const Value& v) {
  if (const RegionId r = textRegion(v))
    st.taint.text.eraseIf([&](const auto& item) { return u_.within(item.first, r); });
  for (RegionId r = textRegion(v); r; r = u_.get(r).parent)
    st.taint.text.erase(r);
  if (v.isSym())
    st.taint.values.erase(v.id);
}

void Engine::markText(State& st, const Value& v, std::uint16_t flags) {
  RegionId r = textRegion(v);
  for (; r; r = u_.get(r).parent) {
    if (Taint* t = st.taint.text.find(r)) {
      t->flags |= flags;
      return;
    }
  }
  if (v.isSym()) {
    if (Taint* t = st.taint.values.find(v.id))
      t->flags |= flags;
  }
}

/// Characters a fixed array can hold (0: unknown).
std::uint32_t Engine::capacityOf(const Value& pointer) {
  const RegionId r = textRegion(pointer);
  const Extent* e = r ? u_.extent(r) : nullptr;
  return e && e->element ? static_cast<std::uint32_t>(e->bytes / e->element) : 0;
}

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

void Engine::taintEntry(State& st) {
  const std::string& name = fn_.name;
  if (name != "main" && name != "wmain" && name != "_tmain")
    return;
  int index = 0;
  for (const ir::Node* k : fn_.kids) {
    if (!k || k->kind != K::ParmVar)
      continue;
    if (index++ != 1 || k->declId < 0 || (!isPointerType(k->type) && !isArrayType(k->type)))
      continue;
    Taint t;
    t.source = k;
    t.flags = Taint::kExternal;
    const RegionId variable = u_.region(RegionKind::Local, 0, k->declId);
    if (isArrayType(k->type)) { // `char *argv[]`
      st.taint.text[variable] = t;
      continue;
    }
    const Value argv = fresh(k->name, k->type);
    st.store[variable] = argv;
    taintText(st, argv, t);
  }
}

void Engine::taintRead(State& st, RegionId region, const Value& v, const ir::Type* type) {
  if (st.taint.text.empty())
    return;
  const Taint* found = regionTaint(st, region);
  if (!found)
    return;
  Taint t = *found;
  if (isPointerValue(v)) {
    taintText(st, v, t); // argv[i]: what it points to came along
    return;
  }
  if (!v.isSym())
    return;
  if (isCharacterType(type)) {
    const Region r = u_.get(region);
    const bool element = r.kind == RegionKind::Element;
    const bool pointee = u_.rootKind(region) == RegionKind::Pointee;
    if (element || pointee) {
      t.flags |= Taint::kCharacter;
      if (!element || r.index == 0)
        t.flags |= Taint::kFirst;
      t.from = element ? r.parent : region;
    }
  }
  st.taint.values[v.id] = t;
}

void Engine::taintWrite(State& st, const Place& p, const Value& v) {
  if (!p.region || (st.taint.text.empty() && st.taint.values.empty()))
    return;
  const Region target = u_.get(p.region);
  const std::optional<Taint> text =
      isPointerValue(v) || v.kind == Value::Kind::Aggregate || isRecordType(p.type)
          ? textTaint(st, v)
          : std::nullopt;
  // The members of a union are the same bytes: what one holds, all do.
  if (p.unionMember) {
    const std::optional<Taint> in = text ? text : valueTaint(st, v);
    st.taint.text.eraseIf([&](const auto& item) { return u_.within(item.first, target.parent); });
    if (in)
      st.taint.text[target.parent] = *in;
    return;
  }
  if (target.kind == RegionKind::Element) {
    RegionId array = target.parent;
    while (u_.get(array).kind == RegionKind::Element)
      array = u_.get(array).parent;
    std::optional<Taint> in = text ? text : valueTaint(st, v);
    if (in) {
      // A character copied by hand, or a tainted pointer kept in a list.
      in->flags &= static_cast<std::uint16_t>(~(Taint::kCharacter | Taint::kFirst));
      in->from = 0;
      if (const Taint* old = st.taint.text.find(array))
        in = mergeTaint(*old, *in);
      st.taint.text[array] = *in;
    } else if (target.index == 0 && v.kind == Value::Kind::Int && v.bits == 0) {
      st.taint.text.erase(array); // the text is empty now
    }
    return;
  }
  st.taint.text.eraseIf([&](const auto& item) { return u_.within(item.first, p.region); });
  if (text)
    st.taint.text[p.region] = *text;
}

/// The literal 0.0 is followed too, so that a check on it is recorded.
void Engine::taintZero(State& st, const Value& v, const ir::Node* n) {
  Taint t;
  t.source = n;
  st.taint.values[v.id] = t;
}

/// A record or array declared with a tainted initializer.
void Engine::taintInit(State& st, RegionId region, const Value& v) {
  if (const auto t = textTaint(st, v))
    st.taint.text[region] = *t;
}

/// An object built from `parts` (initializer list, constructor).
void Engine::taintBuilt(State& st, const Value& object, const std::vector<Value>& parts) {
  if (!object.isSym() && object.kind != Value::Kind::Aggregate)
    return;
  std::optional<Taint> out;
  for (const Value& v : parts) {
    std::optional<Taint> t = textTaint(st, v);
    if (!t)
      t = valueTaint(st, v);
    if (t)
      out = out ? mergeTaint(*out, *t) : *t;
  }
  if (!out)
    return;
  if (object.isSym())
    st.taint.values[object.id] = *out;
  else
    st.taint.text[object.id] = *out;
}

std::vector<std::pair<std::vector<RegionId>, Taint>> Engine::memberTaint(const State& st,
                                                                         RegionId record) const {
  std::vector<std::pair<std::vector<RegionId>, Taint>> out;
  for (const auto& [region, taint] : st.taint.text) {
    if (!region || region == record || !u_.within(region, record))
      continue;
    std::vector<RegionId> path;
    for (RegionId r = region; r != record; r = u_.get(r).parent)
      path.push_back(r);
    out.emplace_back(std::move(path), taint);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Numbers put together from the bytes of a buffer
// ---------------------------------------------------------------------------

namespace {

/// Under parentheses and conversions, the one written included.
const ir::Node* underCasts(const ir::Node* n) {
  n = strip(n);
  while (n && n->kind == K::Cast && !n->kids.empty())
    n = strip(n->kids.back());
  return n;
}

bool byteElement(const ir::Type* t) {
  return t && t->pointee &&
         (t->pointee->sizeBytes == 1 || t->pointee->canonicalKind == ir::Type::Kind::Void);
}

/// `*(const uint32_t*)(p + 4)` with `p` a pointer to bytes.
bool wideThroughCast(const ir::Node* at) {
  const ir::Node* n = strip(at);
  if (!n || n->kids.empty() ||
      !((n->kind == K::Unary && n->opSpelling == "*") || n->kind == K::ArraySubscript))
    return false;
  n = strip(n->kids.front());
  if (!n || n->kind != K::Cast || n->kids.empty() || byteElement(n->type))
    return false;
  for (n = strip(n->kids.back()); n; n = strip(n->kids.back())) {
    if (byteElement(n->type))
      return true;
    if (n->kind != K::Cast || n->kids.empty())
      return false;
  }
  return false;
}

} // namespace

void Engine::noteParsed(State& st, const Value& v, RegionId region, const ir::Type* type,
                        const ir::Node* at) {
  if (!v.isSym() || !at || !region)
    return;
  // Memory the function was given, or a buffer of its own which holds input.
  if (u_.rootKind(region) != RegionKind::Pointee) {
    const Taint* filled = regionTaint(st, region);
    if (!filled || !filled->external())
      return;
  }
  const auto t = midend::intTypeOf(type);
  if (!t || t->isBool)
    return;
  // What the unit puts into a buffer byte by byte is its own data.
  if (WrapperFacts* facts = wrapperFacts(); facts && facts->fillsBuffer(memberOfElement(at)))
    return;
  if (t->width == 8) {
    parsed_.emplace(v.id, at);
    return;
  }
  if (t->width >= 16 && !st.taint.values.find(v.id) && wideThroughCast(at)) {
    Taint taint;
    taint.source = at;
    taint.flags = Taint::kExternal | Taint::kGuessed;
    st.taint.values[v.id] = taint;
    assembled_[v.id] = {static_cast<int>(t->width), at};
  }
}

const ir::Node* Engine::numberFromBytes(const ir::Node* call, const std::vector<Value>& args,
                                        int dst, int src) {
  if (args.size() < 3 || static_cast<size_t>(dst) + 1 >= call->kids.size() ||
      static_cast<size_t>(src) + 1 >= call->kids.size())
    return nullptr;
  const ir::Node* to = underCasts(call->kids[dst + 1]);
  if (!to || to->kind != K::Unary || to->opSpelling != "&" || to->kids.empty())
    return nullptr;
  const ir::Node* number = strip(to->kids.front());
  const auto type = midend::intTypeOf(number ? number->type : nullptr);
  const Value& length = args.back();
  if (!type || type->width < 16 || length.kind != Value::Kind::Int ||
      length.bits * 8 != static_cast<long long>(type->width))
    return nullptr;
  const ir::Node* from = underCasts(call->kids[src + 1]);
  if (!from || !(byteElement(from->type) || (from->type && from->type->elementType &&
                                             from->type->elementType->sizeBytes == 1)))
    return nullptr;
  const RegionId r = targetOf(args[src]);
  return r && u_.rootKind(r) == RegionKind::Pointee ? from : nullptr;
}

void Engine::taintAssembled(State& st, const std::string& op, const Value& a, const Value& b,
                            const Value& out) {
  const bool shift = op == "<<", times = op == "*", join = op == "|" || op == "+";
  if (!out.isSym() || !(shift || times || join) || (parsed_.empty() && assembled_.empty()))
    return;
  /// How many bits of the buffer `v` holds (0: none), and where they are from.
  const auto part = [&](Value v) -> Assembly {
    bool unsignedByte = false;
    for (int depth = 0; v.isSym() && depth < 4; ++depth) {
      if (const auto it = assembled_.find(v.id); it != assembled_.end())
        return it->second;
      const SymInfo& info = u_.sym(v.id);
      if (const auto it = parsed_.find(v.id); it != parsed_.end()) {
        // A signed byte shifted up keeps its sign: not a plain number.
        if (unsignedByte || (info.type && !info.type->isSigned))
          return {8, it->second};
        return {};
      }
      if (info.op.rfind("cast", 0) == 0 && info.args.size() == 1) {
        unsignedByte = unsignedByte || info.op == "cast8u";
        v = info.args[0];
      } else if (info.op == "&" && info.args.size() == 2 && info.args[1].kind == Value::Kind::Int &&
                 info.args[1].bits == 0xFF) {
        unsignedByte = true;
        v = info.args[0];
      } else {
        break;
      }
    }
    return {};
  };
  const Assembly x = part(a), y = part(b);
  Assembly made;
  if (shift || times) {
    const Value& factor = shift || x.bits ? b : a;
    const Assembly& bytes = shift || x.bits ? x : y;
    if (!bytes.bits || factor.kind != Value::Kind::Int)
      return;
    int up = 0;
    if (shift)
      up = factor.bits > 0 && factor.bits % 8 == 0 && factor.bits < 64
               ? static_cast<int>(factor.bits)
               : 0;
    else
      up = factor.bits == 0x100       ? 8
           : factor.bits == 0x10000   ? 16
           : factor.bits == 0x1000000 ? 24
                                      : 0;
    if (!up)
      return;
    made = {bytes.bits + up, bytes.at};
  } else {
    // Both sides are bytes of the buffer and one has been moved up: `a + b`
    // of two bytes is a sum, not a number written in two bytes, and `n + 3`
    // is what arithmetic makes of one, with the checks it was given.
    const Assembly& wide = x.bits >= y.bits ? x : y;
    if (wide.bits <= 8 || !x.bits || !y.bits)
      return;
    made = {wide.bits + (op == "+" && x.bits == y.bits), wide.at};
  }
  made.bits = std::min(made.bits, 64);
  assembled_[out.id] = made;
  Taint taint;
  taint.source = made.at;
  taint.flags = Taint::kExternal | Taint::kGuessed;
  const auto type = u_.sym(out.id).type;
  if (type && made.bits < static_cast<int>(type->width) && made.bits < 63)
    taint.bits = static_cast<std::uint8_t>(made.bits);
  if (!st.taint.values.find(out.id))
    st.taint.values[out.id] = taint;
  if (taint.bits) {
    const midend::IntRange r{true, 0, (1LL << made.bits) - 1};
    std::optional<midend::IntRange>& have = st.facts[out.id].range;
    if (!have || have->lo < r.lo || have->hi > r.hi)
      have = r;
  }
}

// ---------------------------------------------------------------------------
// Conditions
// ---------------------------------------------------------------------------

/// The tainted symbols a value was computed from, where a bound on the value
/// bounds them too.
void Engine::markValue(State& st, const Value& v, std::uint16_t flags, int depth) {
  if (!v.isSym() || depth > 6 || !flags)
    return;
  if (Taint* t = st.taint.values.find(v.id)) {
    t->flags |= flags;
    const SymId alias = t->alias;
    if (alias && alias != v.id) { // abs(x): both sides of x
      std::uint16_t both = flags;
      if (flags & (Taint::kLow | Taint::kHigh))
        both |= Taint::kLow | Taint::kHigh;
      markValue(st, Value::sym(alias), both, depth + 1);
    }
    return;
  }
  const SymInfo info = u_.sym(v.id);
  // `if (t + off > end)`: a test of where a pointer got to limits how far.
  if (info.pointer && (info.op == "+" || info.op == "-") && info.args.size() == 2) {
    markValue(st, info.args[1], flags, depth + 1);
    markValue(st, info.args[0], flags, depth + 1);
    return;
  }
  if (!info.interned)
    return;
  const std::string& op = info.op;
  if (op.rfind("cast", 0) != 0 && op != "+" && op != "-" && op != "*" && op != "/")
    return;
  if (op == "*" && info.args.size() == 2 && info.args[0].id == info.args[1].id &&
      (flags & (Taint::kLow | Taint::kHigh)))
    flags |= Taint::kLow | Taint::kHigh; // x * x < limit
  for (const Value& a : info.args)
    markValue(st, a, flags, depth + 1);
}

/// What the path learned from a comparison with the result of a library call,
/// or with a character of a tainted text.
void Engine::checkedText(State& st, const Value& x, const Value& other, bool equal) {
  if (!x.isSym())
    return;
  const SymInfo info = u_.sym(x.id);
  const bool otherZero =
      other.kind == Value::Kind::Null || (other.kind == Value::Kind::Int && other.bits == 0);
  // The answer to a question about the text (testOfInput).
  if (info.op.size() == 2 && info.op[0] == '?' && info.op[1] != 'n') {
    const char mode = info.op[1];
    const bool shown = mode == '='   ? !equal && otherZero // it answered yes
                       : mode == 'z' ? equal && otherZero  // it answered no
                       : mode == 'f' ? equal               // a place in the text, or npos
                                     : !equal;             // not the end of a container
    if (shown) {
      for (const Value& a : info.args)
        markText(st, a, Taint::kText);
    }
    return;
  }
  const ir::Node* call = info.source;
  if (call && call->kind == K::Call && !call->kids.empty() && !info.args.empty()) {
    const ir::Node* callee = strip(call->kids.front());
    const std::string_view name = callee ? std::string_view(callee->name) : std::string_view();
    static const Names compares{"strcmp",   "strncmp",     "memcmp",    "strcasecmp", "stricmp",
                                "_stricmp", "strncasecmp", "strnicmp",  "_strnicmp",  "wcscmp",
                                "wcsncmp",  "_wcsicmp",    "_wcsnicmp", "strcoll",    "fnmatch",
                                "regexec",  "lstrcmpA",    "lstrcmpiA"};
    static const Names searches{"strchr", "strrchr", "strstr", "strcasestr", "strpbrk", "memchr",
                                "wcschr", "wcsrchr", "wcsstr", "wcspbrk",    "_mbschr", "_mbsrchr"};
    static const Names classes{"isalnum",  "isalpha",  "isdigit",  "isxdigit",
                               "iswalnum", "iswalpha", "iswdigit", "iswxdigit",
                               "ispunct",  "iswpunct", "__isctype"};
    if (compares.count(name)) {
      if (equal && otherZero) {
        for (const Value& a : info.args)
          markText(st, a, Taint::kText);
      }
    } else if (searches.count(name)) {
      if (equal && otherZero && info.args.size() > 1) {
        // Looking for the end of a line is how input is trimmed.
        const Value needle = info.args[1];
        bool trims = needle.kind == Value::Kind::Int && isLineEnd(needle.bits);
        if (call->kids.size() > 2) {
          if (const auto s = literalText(call->kids[2]))
            trims = *s == "\\n" || *s == "\\r" || *s == "\\r\\n";
        }
        if (!trims)
          markText(st, info.args[0], Taint::kText);
      }
    } else if (name == "strlen" || name == "wcslen" || name == "strnlen") {
      markText(st, info.args[0], Taint::kLength);
      if (equal && otherZero)
        untaintText(st, info.args[0]);
    } else if (classes.count(name)) {
      if (const auto t = valueTaint(st, info.args[0]); t && t->from) {
        if (Taint* text = st.taint.text.find(t->from))
          text->flags |= Taint::kText;
      }
    }
    return;
  }
  // The macro form of isalnum and friends: `table[c] & mask`.
  if (info.op == "&") {
    for (Value a : info.args) {
      for (int depth = 0; a.isSym() && depth < 4; ++depth) {
        const SymInfo& read = u_.sym(a.id);
        if (read.source && read.source->kind == K::ArraySubscript && !read.args.empty()) {
          if (const auto t = valueTaint(st, read.args[0]); t && t->from) {
            if (Taint* text = st.taint.text.find(t->from))
              text->flags |= Taint::kText;
          }
          return;
        }
        if (read.args.size() != 1)
          break;
        a = read.args[0];
      }
    }
  }
  const Taint* t = st.taint.values.find(x.id);
  if (!t || !t->from || other.kind != Value::Kind::Int)
    return;
  const Taint seen = *t;
  if (!isLineEnd(other.bits)) {
    if (Taint* text = st.taint.text.find(seen.from))
      text->flags |= Taint::kText;
  } else if (other.bits == 0 && equal && seen.has(Taint::kFirst)) {
    st.taint.text.erase(seen.from); // an empty text
  }
}

RegionId Engine::namedObject(const State& st, const ir::Node* expr, RegionId self) {
  RegionId r = self;
  expr = strip(expr);
  while (expr && expr->kind == K::Cast && !expr->kids.empty())
    expr = strip(expr->kids.back());
  if (!r && expr && expr->kind == K::DeclRef && expr->declId >= 0 && !isPointerType(expr->type))
    r = u_.region(locals_.count(expr->declId) ? RegionKind::Local : RegionKind::Global, 0,
                  expr->declId);
  // A reference stands for what it was bound to.
  if (r) {
    if (const Value* v = st.store.find(r); v && v->kind == Value::Kind::Addr)
      r = v->id;
  }
  return r;
}

std::optional<Value> Engine::testOfInput(State& st, const ir::Node* call, const ir::Node* callee,
                                         const std::string& name, const std::vector<Value>& args,
                                         RegionId self) {
  if (!callee || (st.taint.text.empty() && st.taint.values.empty()))
    return std::nullopt;
  const bool method = callee->kind == K::MemberRef && !callee->method.empty();
  const std::string& f = method ? callee->method : name;
  static const Names finds{"find",
                           "rfind",
                           "find_first_of",
                           "find_last_of",
                           "find_if",
                           "find_first_not_of",
                           "find_last_not_of"};
  static const Names asks{"count",  "contains", "compare",     "starts_with", "ends_with", "all_of",
                          "any_of", "none_of",  "regex_match", "size",        "length"};
  if (!finds.count(f) && !asks.count(f))
    return std::nullopt;
  const auto tainted = [&](const Value& v) { return textTaint(st, v).has_value(); };
  const size_t shift = 1; // the callee comes first
  const auto argExpr = [&](size_t i) -> const ir::Node* {
    return i + shift < call->kids.size() ? strip(call->kids[i + shift]) : nullptr;
  };
  // What `s.begin()` or `buf` runs over.
  const auto ranged = [&](size_t i) -> Value {
    const ir::Node* e = argExpr(i);
    while (e && (e->kind == K::Cast || e->kind == K::Construct) && !e->kids.empty())
      e = strip(e->kids.back());
    if (e && e->kind == K::Call && !e->kids.empty()) {
      const ir::Node* m = strip(e->kids.front());
      if (m && m->kind == K::MemberRef && (m->method == "begin" || m->method == "cbegin") &&
          !m->kids.empty()) {
        if (const RegionId r = namedObject(st, m->kids.front(), 0))
          return Value::address(r);
      }
    }
    return i < args.size() ? args[i] : Value{};
  };

  char mode = 0;
  std::vector<Value> about;
  if (method) {
    const RegionId r = callee->kids.empty() ? 0 : namedObject(st, callee->kids.front(), self);
    const Value object = r ? Value::address(r) : Value{};
    const bool own = r && tainted(object);
    const bool given = !args.empty() && tainted(args[0]);
    if (finds.count(f)) {
      if (own) {
        // Looking for the end of a line is how input is trimmed.
        const auto s = literalText(argExpr(0));
        const bool trims =
            (!args.empty() && args[0].kind == Value::Kind::Int && isLineEnd(args[0].bits)) ||
            (s && (*s == "\\n" || *s == "\\r" || *s == "\\r\\n"));
        if (trims)
          return std::nullopt;
        mode = 'f';
        about = {object};
      } else if (given && f == "find") {
        mode = 'F';
        about = {args[0]};
      }
    } else if (f == "count" || f == "contains") {
      if (given && !own) {
        mode = '=';
        about = {args[0]};
      } else if (own && f == "contains") {
        mode = 'z';
        about = {object};
      }
    } else if (f == "compare" && (own || given)) {
      mode = 'z';
      if (own)
        about.push_back(object);
      if (given)
        about.push_back(args[0]);
    } else if ((f == "size" || f == "length") && own) {
      mode = 'n'; // how long it is: emptied() reads it
      about = {object};
    } else if ((f == "starts_with" || f == "ends_with") && own) {
      mode = '=';
      about = {object};
    }
  } else if (!args.empty()) {
    const Value range = ranged(0);
    if (finds.count(f)) {
      if (args.size() > 2 && tainted(args[2])) {
        mode = 'F';
        about = {args[2]};
      } else if (args.size() > 2 && tainted(range)) {
        mode = 'f';
        about = {range};
      }
    } else if ((f == "all_of" || f == "none_of" || f == "regex_match") && tainted(range)) {
      mode = '=';
      about = {range};
    } else if (f == "any_of" && tainted(range)) {
      mode = 'z';
      about = {range};
    }
  }
  if (!mode)
    return std::nullopt;
  const Value answer = fresh(f, call->type);
  SymInfo& info = u_.sym(answer.id);
  info.op = std::string("?") + mode;
  info.args = std::move(about);
  return answer;
}

void Engine::testOfOperator(State& st, const std::string& name, const std::vector<Value>& values,
                            const Value& result) {
  if (name == "operator[]" && !values.empty()) { // `text[i]`: a character of it
    characterOf(st, textRegion(values[0]), result);
    return;
  }
  const bool eq = name == "operator==";
  if ((!eq && name != "operator!=") || !result.isSym() ||
      (st.taint.text.empty() && st.taint.values.empty()))
    return;
  std::string op;
  std::vector<Value> about;
  for (const Value& v : values) {
    if (!v.isSym())
      continue;
    const SymInfo& found = u_.sym(v.id);
    if (found.op == "?F" || found.op == "?f") { // compared with end()
      op = eq == (found.op == "?F") ? "?z" : "?=";
      about = found.args;
      break;
    }
  }
  if (op.empty()) {
    for (const Value& v : values) {
      if (textTaint(st, v))
        about.push_back(v);
    }
    op = eq ? "?=" : "?z";
  }
  if (about.empty())
    return;
  SymInfo& info = u_.sym(result.id);
  info.op = std::move(op);
  info.args = std::move(about);
}

void Engine::characterOf(State& st, RegionId from, const Value& v) {
  while (from && !st.taint.text.find(from))
    from = u_.get(from).parent;
  if (!from || !v.isSym())
    return;
  const auto type = intTypeOfValue(v);
  if (!type || type->width != 8 || type->isBool)
    return;
  Taint t = *st.taint.text.find(from);
  t.flags |= Taint::kCharacter;
  t.from = from;
  st.taint.values[v.id] = t;
}

void Engine::taintElement(State& st, const ir::Node* var) {
  const auto it = ranges_.find(var->declId);
  if (it == ranges_.end() || st.taint.text.empty())
    return;
  RegionId from = namedObject(st, it->second, 0);
  while (from && !st.taint.text.find(from))
    from = u_.get(from).parent;
  if (!from)
    return;
  const bool reference = isPointerType(var->type) || isReferenceType(var->type);
  const ir::Type* element = reference ? var->type->pointee : var->type;
  if (!isCharacterType(element))
    return;
  Taint t = *st.taint.text.find(from);
  t.flags |= Taint::kCharacter;
  t.from = from;
  const Value* held = st.store.find(u_.region(RegionKind::Local, 0, var->declId));
  if (!held || !held->isSym())
    return;
  if (!reference) {
    st.taint.values[held->id] = t;
    return;
  }
  if (const RegionId to = targetOf(*held)) {
    const Value c = fresh(var->name, element);
    st.store[to] = c;
    st.taint.values[c.id] = t;
  }
}

void Engine::emptied(State& st, Value v) {
  for (int depth = 0; v.isSym() && depth < 4; ++depth) {
    const SymInfo info = u_.sym(v.id);
    if (info.op.rfind("cast", 0) == 0 && info.args.size() == 1) {
      v = info.args[0];
      continue;
    }
    if ((info.op == "?n" || info.op == "strlen" || info.op == "wcslen") && !info.args.empty())
      untaintText(st, info.args[0]);
    return;
  }
}

/// `y` when `v` is `constant / y`, through conversions.
Value Engine::divisorOfConstant(Value v) const {
  for (int depth = 0; v.isSym() && depth < 4; ++depth) {
    const SymInfo& info = u_.sym(v.id);
    if (info.op == "/" && info.args.size() == 2 && info.args[0].kind == Value::Kind::Int)
      return info.args[1];
    if (info.args.size() != 1 || info.op.rfind("cast", 0) != 0)
      break;
    v = info.args[0];
  }
  return Value{};
}

/// `a op b == truth` holds on this path from here on.
void Engine::taintChecked(State& st, CmpOp op, const Value& a, const Value& b, bool truth) {
  if (st.taint.values.empty() && st.taint.text.empty())
    return;
  for (const bool left : {true, false}) {
    const Value& x = left ? a : b;
    const Value& other = left ? b : a;
    std::uint16_t flags = 0;
    bool zero =
        other.kind == Value::Kind::Null || (other.kind == Value::Kind::Int && other.bits == 0);
    if (other.isSym()) { // the literal 0.0 (`area != 0.0`)
      const ir::Node* literal = u_.sym(other.id).source;
      zero = literal && literal->kind == K::FloatingLiteral && literal->floatValue == 0.0;
    }
    if (op == CmpOp::Eq) {
      if (truth)
        flags |= Taint::kLow | Taint::kHigh;
      if (zero)
        flags |= Taint::kZero;
    } else {
      flags |= left == truth ? Taint::kHigh : Taint::kLow;
      flags |= Taint::kZero;
    }
    // `a > MAX / b` is how a product is checked before it is formed: it limits
    // both factors. Otherwise a limit that is unchecked input limits nothing.
    if (const Value factor = divisorOfConstant(other); factor.isSym()) {
      markValue(st, factor, flags, 0);
    } else if (const auto limit = valueTaint(st, other);
               limit && limit->external() && !limit->has(Taint::kGuessed)) {
      const std::uint16_t sides = static_cast<std::uint16_t>(Taint::kLow | Taint::kHigh);
      flags &= static_cast<std::uint16_t>(~sides | (limit->flags & sides));
    }
    markValue(st, x, flags, 0);
    // The variable holding the number remembers too: an unknown call makes an
    // escaped one be read again, which must not undo the check.
    if (x.isSym() && !st.taint.text.empty()) {
      for (const auto& [region, value] : st.store) {
        if (value.isSym() && value.id == x.id)
          checkedPlace(st, region, flags);
      }
    }
    checkedText(st, x, other, op == CmpOp::Eq && truth);
    // `len <= 0`: a loop over the text which does not run has nothing to see.
    if (zero && ((op == CmpOp::Lt && !left && !truth) || (op == CmpOp::Le && left && truth) ||
                 (op == CmpOp::Eq && truth)))
      emptied(st, x);
  }
}

/// A member of a record read as a whole gets a note of its own: what was
/// shown of it says nothing about the other members.
void Engine::checkedPlace(State& st, RegionId region, std::uint16_t flags) {
  for (RegionId r = region; r; r = u_.get(r).parent) {
    if (const Taint* t = st.taint.text.find(r)) {
      if (r != region && u_.get(region).kind != RegionKind::Field)
        return;
      Taint own = *t;
      own.flags |= flags & Taint::kChecks;
      st.taint.text[region] = own;
      return;
    }
  }
}

/// glibc's isalnum(c) reads a table: the value read keeps what it asks about.
Outs Engine::classTest(State st, const ir::Node* n) {
  Outs out;
  for (Out& i : eval(std::move(st), n->kids[1])) {
    const Value v = fresh("(ctype)", n->type);
    SymInfo& info = u_.sym(v.id);
    info.source = n;
    info.args = {i.value};
    out.push_back({std::move(i.state), v});
  }
  return out;
}

// ---------------------------------------------------------------------------
// Calls
// ---------------------------------------------------------------------------

TaintPlan Engine::taintBefore(const State& st, const ir::Node* call, const ir::Node* callee,
                              const std::string& name, const std::vector<Value>& args,
                              RegionId self) {
  TaintPlan plan;
  plan.call = call;
  const bool function = isFunctionName(callee);
  const bool method = callee && callee->kind == K::MemberRef && !callee->method.empty();
  const bool anything = !st.taint.values.empty() || !st.taint.text.empty();
  // `call->kids` holds the callee first, except for a constructor.
  const size_t shift = callee ? 1 : 0;
  const auto argExpr = [&](size_t i) -> const ir::Node* {
    return i + shift < call->kids.size() ? call->kids[i + shift] : nullptr;
  };
  const auto declsOf = [&](size_t i) {
    std::vector<int> out;
    declRefs(argExpr(i), out);
    return out;
  };
  const auto textOfArg = [&](size_t i) {
    return i < args.size() ? textTaint(st, args[i]) : std::nullopt;
  };
  const auto anyOfArg = [&](size_t i) -> std::optional<Taint> {
    if (i >= args.size())
      return std::nullopt;
    if (const auto t = textTaint(st, args[i]))
      return t;
    return valueTaint(st, args[i]);
  };
  const auto entering = [&](std::uint16_t flags) {
    Taint t;
    t.source = call;
    t.flags = flags;
    return t;
  };
  const auto step = [&](TaintStep::Op op, const Value& to, const Taint& t) -> TaintStep& {
    plan.steps.push_back({op, to, t, {}, {}});
    return plan.steps.back();
  };

  if (method) {
    const ir::Node* base = callee->kids.empty() ? nullptr : strip(callee->kids.front());
    const std::string& m = callee->method;
    if (!base)
      return plan;
    if (isInputStream(base)) {
      if ((m == "getline" || m == "get" || m == "read" || m == "readsome") && !args.empty() &&
          isPointerValue(args[0])) {
        Taint t = entering(Taint::kExternal);
        t.maxLength = capacityOf(args[0]);
        step(TaintStep::Op::Set, args[0], t).toDecls = declsOf(0);
      }
      return plan;
    }
    // The object: what the call was found to work on, or the variable named.
    RegionId region = self;
    std::vector<int> named;
    declRefs(base, named);
    if (!region && base->kind == K::DeclRef && base->declId >= 0 &&
        !isPointerType(typeOf(callee->kids.front())))
      region = u_.region(locals_.count(base->declId) ? RegionKind::Local : RegionKind::Global, 0,
                         base->declId);
    if (!anything || !region)
      return plan;
    const Value object = Value::address(region);
    const auto own = textTaint(st, object);
    if (m == "c_str" || m == "data" || m == "substr" || m == "str") {
      if (own)
        step(TaintStep::Op::ResultText, Value{}, *own);
    } else if (m == "append" || m == "operator+=" || m == "push_back" || m == "insert" ||
               m == "assign") {
      std::optional<Taint> in;
      for (size_t i = 0; i < args.size() && !in; ++i)
        in = anyOfArg(i);
      if (in) {
        TaintStep& s = step(TaintStep::Op::Add, object, *in);
        s.toDecls = named;
        s.fromDecls = declsOf(0);
      } else if (m == "assign") {
        step(TaintStep::Op::Clear, object, {});
      }
    } else if (m == "clear") {
      step(TaintStep::Op::Clear, object, {});
    }
    return plan;
  }

  if (!callee) { // a constructor: std::string s(text)
    std::optional<Taint> in;
    for (size_t i = 0; anything && i < args.size() && !in; ++i)
      in = anyOfArg(i);
    if (in)
      step(TaintStep::Op::Result, Value{}, *in);
    return plan;
  }
  if (!function)
    return plan;

  // --- sources ---------------------------------------------------------------
  // std::getline(stream, text) fills its second argument.
  if (name == "getline" && args.size() >= 2 && isInputStream(leftmostStream(argExpr(0)))) {
    step(TaintStep::Op::Set, args[1], entering(Taint::kExternal)).toDecls = declsOf(1);
    return plan;
  }
  if (kTextResults.count(name)) {
    // Where the user's own files are is the system's to say.
    static const Names places{"HOME",           "TMPDIR",        "TMP",          "TEMP",
                              "USERPROFILE",    "APPDATA",       "LOCALAPPDATA", "XDG_CONFIG_HOME",
                              "XDG_CACHE_HOME", "XDG_DATA_HOME", "SystemRoot",   "windir"};
    if (const auto variable = literalText(argExpr(0)); variable && places.count(*variable))
      return plan;
    step(TaintStep::Op::ResultText, Value{}, entering(Taint::kExternal));
    return plan;
  }
  if (kCharResults.count(name)) {
    step(TaintStep::Op::Result, Value{}, entering(Taint::kExternal | Taint::kByte));
    return plan;
  }
  if (kRandomResults.count(name)) {
    step(TaintStep::Op::Result, Value{}, entering(Taint::kRandom));
    return plan;
  }
  if (const auto found = bufferSource(name);
      found && static_cast<size_t>(found->out) < args.size() && isPointerValue(args[found->out])) {
    const BufferSource& source = *found;
    Taint t = entering(Taint::kExternal);
    std::uint32_t limit = capacityOf(args[source.out]);
    const auto constant = [&](int i) -> long long {
      return i >= 0 && static_cast<size_t>(i) < args.size() && args[i].kind == Value::Kind::Int
                 ? args[i].bits
                 : -1;
    };
    long long asked = constant(source.size);
    if (source.count >= 0) {
      const long long n = constant(source.count);
      asked = asked >= 0 && n >= 0 && asked < (1LL << 30) && n < (1LL << 30) ? asked * n : -1;
    }
    if (asked > 0 && source.terminated)
      --asked;
    if (asked > 0 && (!limit || asked < limit))
      limit = static_cast<std::uint32_t>(std::min<long long>(asked, 1LL << 30));
    t.maxLength = limit;
    step(TaintStep::Op::Set, args[source.out], t).toDecls = declsOf(source.out);
    return plan;
  }
  if (const auto found = scanSource(name);
      found && static_cast<size_t>(found->format) < args.size()) {
    const ScanSource& scan = *found;
    std::optional<Taint> input;
    if (scan.input >= 0) {
      input = textOfArg(scan.input);
      if (!input)
        return plan;
    }
    const auto format = literalText(argExpr(scan.format));
    const std::vector<Conversion> list = format ? conversions(*format) : std::vector<Conversion>{};
    const bool checkedSizes = name.size() > 2 && name.compare(name.size() - 2, 2, "_s") == 0;
    size_t at = static_cast<size_t>(scan.format) + 1;
    for (size_t n = 0; at < args.size(); ++at, ++n) {
      if (!isPointerValue(args[at]))
        continue;
      const Conversion c = n < list.size() ? list[n] : Conversion{};
      if (c.kind == 'n') { // how far the scan got: a position in the text, not input
        step(TaintStep::Op::Clear, args[at], {});
        continue;
      }
      Taint t = input ? *input : entering(Taint::kExternal);
      t.flags &= static_cast<std::uint16_t>(~Taint::kChecks);
      if (c.whitelist)
        t.flags |= Taint::kText;
      t.maxLength = c.width;
      if (c.kind == 's' || c.kind == '[' || c.kind == 'S') {
        if (checkedSizes)
          t.maxLength = capacityOf(args[at]);
        else if (input && input->maxLength && (!c.width || input->maxLength < c.width))
          t.maxLength = input->maxLength;
      }
      TaintStep& s = step(TaintStep::Op::Set, args[at], t);
      s.toDecls = declsOf(at);
      if (scan.input >= 0)
        s.fromDecls = declsOf(scan.input);
      if (checkedSizes && (c.kind == 's' || c.kind == '[' || c.kind == 'c'))
        ++at; // the buffer size follows
    }
    return plan;
  }

  // --- propagation -----------------------------------------------------------
  if (const auto copy = copyOf(name);
      copy && static_cast<size_t>(std::max(copy->dst, copy->src)) < args.size() &&
      isPointerValue(args[copy->dst])) {
    // `memcpy(&n, p + 4, sizeof n)`: a number read out of given bytes.
    if (const auto at = numberFromBytes(call, args, copy->dst, copy->src)) {
      Taint t = entering(Taint::kExternal | Taint::kGuessed);
      t.source = at;
      step(TaintStep::Op::Set, args[copy->dst], t).toDecls = declsOf(copy->dst);
      return plan;
    }
    if (!anything)
      return plan;
    std::optional<Taint> in = textOfArg(copy->src);
    const Value& out = args[copy->dst];
    const RegionId to = out.kind == Value::Kind::Addr ? out.id : 0;
    const bool start = !to || u_.get(to).kind != RegionKind::Element || u_.get(to).index == 0;
    if (in) {
      TaintStep& s =
          step(copy->append || !start ? TaintStep::Op::Add : TaintStep::Op::Set, out, *in);
      s.toDecls = declsOf(copy->dst);
      s.fromDecls = declsOf(copy->src);
    } else if (!copy->append && start) {
      step(TaintStep::Op::Clear, out, {});
    }
    return plan;
  }
  if (formatsIntoFirst(name) && !args.empty() && isPointerValue(args[0])) {
    if (!anything)
      return plan;
    size_t format = 0;
    std::optional<std::string> text;
    for (size_t i = 1; i < args.size() && i <= 3 && !text; ++i) {
      text = literalText(argExpr(i));
      if (text)
        format = i;
    }
    bool characters = false;
    if (text) {
      for (const Conversion& c : conversions(*text))
        characters = characters || c.kind == 'c';
    }
    std::optional<Taint> in;
    std::vector<int> from;
    for (size_t i = 1; i < args.size(); ++i) {
      // A number formatted as digits carries nothing along.
      std::optional<Taint> t = isPointerValue(args[i]) ? textOfArg(i) : std::nullopt;
      if (!t && characters && i > format && !isPointerValue(args[i]))
        t = valueTaint(st, args[i]);
      if (!t)
        continue;
      in = in ? mergeTaint(*in, *t) : *t;
      for (int d : declsOf(i))
        from.push_back(d);
    }
    if (in) {
      TaintStep& s = step(TaintStep::Op::Set, args[0], *in);
      s.toDecls = declsOf(0);
      s.fromDecls = std::move(from);
    } else {
      step(TaintStep::Op::Clear, args[0], {});
    }
    return plan;
  }
  if (name == "memset" || name == "wmemset") {
    if (anything && !args.empty() && args[0].kind == Value::Kind::Addr) {
      const Region r = u_.get(args[0].id);
      if (r.kind != RegionKind::Element || r.index == 0)
        step(TaintStep::Op::Clear, args[0], {});
    }
    return plan;
  }
  if (kTokenizers.count(name) && !args.empty()) {
    // strtok(NULL, …) goes on with the text of the first call (region 0).
    std::optional<Taint> in = textOfArg(0);
    if (in)
      step(TaintStep::Op::Remember, Value{}, *in);
    else if (const Taint* last = st.taint.text.find(0);
             last && nullness(st, args[0]) == Nullness::Null)
      in = *last;
    if (in)
      step(TaintStep::Op::ResultText, Value{}, *in);
    return plan;
  }
  if (kTextOfFirst.count(name)) {
    if (const auto in = textOfArg(0)) {
      TaintStep& s = step(TaintStep::Op::ResultText, Value{}, *in);
      s.fromDecls = declsOf(0);
    }
    return plan;
  }
  if (kNumberOfText.count(name)) {
    if (const auto in = textOfArg(0)) {
      Taint t = *in;
      t.flags &= static_cast<std::uint16_t>(Taint::kExternal);
      t.maxLength = 0;
      step(TaintStep::Op::Result, Value{}, t);
    }
    return plan;
  }
  if (kValueOfFirst.count(name) && !args.empty()) {
    if (auto in = valueTaint(st, args[0])) {
      in->alias = args[0].id;
      step(TaintStep::Op::Result, Value{}, *in);
    }
    return plan;
  }
  if (name == "realpath" && args.size() == 2) {
    if (const auto in = textOfArg(0)) {
      if (isPointerValue(args[1]) && nullness(st, args[1]) != Nullness::Null)
        step(TaintStep::Op::Set, args[1], *in).toDecls = declsOf(1);
      step(TaintStep::Op::ResultText, Value{}, *in);
    }
    return plan;
  }

  if (readerBefore(plan, call, callee, name, args))
    return plan;

  // --- unknown code ----------------------------------------------------------
  if (!anything || findModel(name) || findTransfer(name) || kKeeps.count(name))
    return plan;
  const ir::Type* type = callee->type;
  if (!type || type->kind != ir::Type::Kind::Function)
    return plan;
  for (size_t i = 0; i < args.size() && i < type->paramTypes.size(); ++i) {
    const ir::Type* param = type->paramTypes[i];
    if (!param || param->canonicalKind != ir::Type::Kind::Pointer)
      continue;
    const std::string& s = param->spelling;
    const size_t mark = s.find_last_of("*&");
    const bool constant =
        mark != std::string::npos && s.rfind("const ", 0) == 0 && s.find_first_of("*&") == mark;
    if (!constant && (textOfArg(i) || valueTaint(st, args[i])))
      step(TaintStep::Op::Clear, args[i], {});
  }
  return plan;
}

bool Engine::readerBefore(TaintPlan& plan, const ir::Node* call, const ir::Node* callee,
                          const std::string& name, const std::vector<Value>& args) {
  const ir::Type* type = callee->type;
  if (!type || type->kind != ir::Type::Kind::Function || args.empty() ||
      args.size() > type->paramTypes.size() || findModel(name) || findTransfer(name) ||
      kKeeps.count(name) || bodyOf(callee->declId, name))
    return false;
  const ReaderName reader = readerName(name);
  if (!reader.reads && !reader.width)
    return false;
  if (findExternalModel(name, options_.models))
    return false;

  /// What a parameter points to: null when it is no pointer.
  const auto pointee = [&](size_t i) -> const ir::Type* {
    const ir::Type* p = type->paramTypes[i];
    return p && p->canonicalKind == ir::Type::Kind::Pointer ? p->pointee : nullptr;
  };
  const auto constant = [&](size_t i) {
    const ir::Type* p = type->paramTypes[i];
    const std::string& s = p->spelling;
    const size_t mark = s.find_last_of('*');
    return mark != std::string::npos && s.rfind("const ", 0) == 0 && s.find('*') == mark;
  };
  const auto bytes = [](const ir::Type* t) {
    if (!t)
      return false;
    if (t->canonicalKind == ir::Type::Kind::Void)
      return true;
    const auto i = midend::intTypeOf(t);
    return i && i->width == 8 && !i->isBool;
  };
  const auto integer = [&](size_t i) -> bool {
    return midend::intTypeOf(type->paramTypes[i]).has_value();
  };
  const auto result = midend::intTypeOf(type->returnType);
  const bool status =
      type->returnType && (result || type->returnType->canonicalKind == ir::Type::Kind::Void);
  Taint t;
  t.source = call;
  t.flags = Taint::kExternal | Taint::kGuessed;
  bool found = false;

  // The value: `read_u16(stream)`, `get_bits(gb, 3)`, `load_le32(p)`.
  if (reader.width && result && !result->isBool && args.size() <= 3 && pointee(0) &&
      !midend::intTypeOf(type->returnType).value().isBool &&
      (bytes(pointee(0)) ||
       (pointee(0)->canonicalKind == ir::Type::Kind::Record && !constant(0)))) {
    bool numbers = true;
    for (size_t i = 1; i < args.size(); ++i)
      numbers = numbers && integer(i);
    int width = reader.width;
    if (numbers && reader.counted) {
      for (size_t i = args.size(); i-- > 1;) {
        if (args[i].kind == Value::Kind::Int && args[i].bits > 0 && args[i].bits <= 32) {
          width = static_cast<int>(args[i].bits);
          break;
        }
      }
    }
    // The result must be able to hold what the name says is read.
    if (numbers && static_cast<int>(result->width) >= std::min(width, 32)) {
      if ((reader.plain || reader.counted) && width < static_cast<int>(result->width) && width < 63)
        t.bits = static_cast<std::uint8_t>(width);
      plan.steps.push_back({TaintStep::Op::Result, Value{}, t, {}, {}});
      return true;
    }
  }
  if (!status)
    return false;

  // Through a pointer: `get_u32(stream, &n)`, `stream_read(s, buf, len)`.
  for (size_t i = 0; i < args.size(); ++i) {
    const ir::Type* to = pointee(i);
    if (!to || constant(i) || !isPointerValue(args[i]) || args.size() < 2)
      continue;
    const auto number = midend::intTypeOf(to);
    const bool value = reader.width >= 16 && number && number->width >= 16 &&
                       static_cast<int>(number->width) == reader.width;
    bool buffer = false;
    if (reader.reads && bytes(to) && args.size() >= 3) {
      for (size_t j = i + 1; j < args.size() && !buffer; ++j)
        buffer = integer(j);
    }
    if (!value && !buffer)
      continue;
    Taint in = t;
    if (buffer) {
      for (size_t j = i + 1; j < args.size(); ++j) {
        if (integer(j) && args[j].kind == Value::Kind::Int && args[j].bits > 0 &&
            args[j].bits < (1LL << 30)) {
          in.maxLength = static_cast<std::uint32_t>(args[j].bits);
          break;
        }
      }
    }
    plan.steps.push_back({TaintStep::Op::Set, args[i], in, {}, {}});
    declRefs(i + 1 < call->kids.size() ? call->kids[i + 1] : nullptr, plan.steps.back().toDecls);
    found = true;
  }
  return found;
}

void Engine::taintAfter(State& st, const TaintPlan& plan, const Value& result) {
  for (const TaintStep& s : plan.steps) {
    switch (s.op) {
    case TaintStep::Op::Set:
      taintText(st, s.to, s.taint);
      break;
    case TaintStep::Op::Add: {
      Taint t = s.taint;
      if (const auto old = textTaint(st, s.to)) {
        t = mergeTaint(*old, s.taint);
        if (old->maxLength && s.taint.maxLength)
          t.maxLength = old->maxLength + s.taint.maxLength;
      }
      taintText(st, s.to, t);
      break;
    }
    case TaintStep::Op::Clear:
      untaintText(st, s.to);
      break;
    case TaintStep::Op::Remember:
      st.taint.text[0] = s.taint;
      break;
    case TaintStep::Op::Result:
      if (result.isSym())
        st.taint.values[result.id] = s.taint;
      break;
    case TaintStep::Op::ResultText:
      if (isPointerValue(result))
        taintText(st, result, s.taint);
      else if (result.isSym())
        st.taint.values[result.id] = s.taint;
      break;
    }
    // The steps a trace follows: input arriving, and text moving on.
    if (s.toDecls.empty() || s.op == TaintStep::Op::Clear)
      continue;
    PathEvent e;
    e.kind = s.taint.source == plan.call ? PathEvent::Kind::Source : PathEvent::Kind::Flow;
    e.node = plan.call;
    e.target = s.toDecls.front();
    e.sources = s.fromDecls;
    e.accumulates = s.op == TaintStep::Op::Add;
    record(st, std::move(e));
  }
}

void Engine::taintOperator(State& st, const ir::Node* n, const std::string& name,
                           const std::vector<const ir::Node*>& operands,
                           const std::vector<Value>& values, const Value& result) {
  if (values.size() != 2 || operands.size() != 2)
    return;
  const auto any = [&](const Value& v) {
    std::optional<Taint> t = textTaint(st, v);
    return t ? t : valueTaint(st, v);
  };
  const auto moved = [&](PathEvent::Kind kind, bool accumulates) {
    PathEvent e;
    e.kind = kind;
    e.node = n;
    std::vector<int> to;
    declRefs(operands[0], to);
    if (name == "operator>>") {
      to.clear();
      declRefs(operands[1], to);
    } else {
      declRefs(operands[1], e.sources);
    }
    e.target = to.empty() ? -1 : to.front();
    e.accumulates = accumulates;
    record(st, std::move(e));
  };
  if (name == "operator>>") {
    if (!isInputStream(leftmostStream(operands[0])))
      return;
    Taint t;
    t.source = n;
    t.flags = Taint::kExternal;
    if (isPointerValue(values[1]))
      t.maxLength = 0;
    taintText(st, values[1], t);
    moved(PathEvent::Kind::Source, false);
    return;
  }
  if (st.taint.values.empty() && st.taint.text.empty())
    return;
  if (name == "operator=" || name == "operator+=") {
    const auto in = any(values[1]);
    const bool append = name == "operator+=";
    if (in) {
      Taint t = *in;
      if (const auto old = textTaint(st, values[0]); old && append)
        t = mergeTaint(*old, t);
      taintText(st, values[0], t);
      moved(PathEvent::Kind::Flow, append);
    } else if (!append) {
      untaintText(st, values[0]);
    }
  } else if (name == "operator+") {
    const auto a = any(values[0]), b = any(values[1]);
    if ((a || b) && result.isSym())
      st.taint.values[result.id] = a && b ? mergeTaint(*a, *b) : a ? *a : *b;
  }
}

// ---------------------------------------------------------------------------
// Context
// ---------------------------------------------------------------------------

std::optional<Taint> Context::taintOf(const Value& v) const {
  return engine_->valueTaint(*state_, v);
}
std::optional<Taint> Context::textTaint(const Value& pointer) const {
  return engine_->textTaint(*state_, pointer);
}

} // namespace kagami::engine
