// src/kagami/checkers/api_return.cpp — return values: ignored where failure
// matters (252/273) and compared with the wrong value (253).

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

#include <map>

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

// --- ignored results -------------------------------------------------------

struct Ignored {
  int cwe;
  int integrity;
  Impact impact;
  const char* consequence;
};

const std::map<std::string, Ignored>& ignoredTable() {
  static const std::map<std::string, Ignored> table = [] {
    std::map<std::string, Ignored> t;
    for (const char* n :
         {"setuid", "seteuid", "setgid", "setegid", "setreuid", "setregid", "setresuid",
          "setresgid", "setgroups", "initgroups", "ImpersonateLoggedOnUser",
          "ImpersonateNamedPipeClient", "ImpersonateSelf", "RpcImpersonateClient"})
      t[n] = {273, 4, Impact::High, "on failure the privileges stay as they were"};
    t["chroot"] = {252, 4, Impact::High, "on failure the process is not confined"};
    t["chdir"] = {252, 3, Impact::Medium, "on failure later relative paths name other files"};
    // Not pthread_mutex_lock: a correctly used default mutex does not fail.
    for (const char* n : {"fgets", "fgetws", "fread"})
      t[n] = {252, 3, Impact::Medium, "on failure the buffer is not filled"};
    for (const char* n : {"read", "recv", "recvfrom"})
      t[n] = {252, 3, Impact::Medium, "the number of bytes received is unknown"};
    // A handle thrown away: whether there is one is unknown, and it cannot be closed.
    for (const char* n : {"CreateMutexA", "CreateMutexW", "CreateNamedPipeA", "CreateNamedPipeW",
                          "CreateFileA", "CreateFileW"})
      t[n] = {252, 3, Impact::Medium, "the handle is lost, and so is whether there is one"};
    t["rename"] = {252, 2, Impact::Low, "the file may still have its old name"};
    t["remove"] = {252, 1, Impact::Low, "the file may still exist"};
    return t;
  }();
  return table;
}

bool isScanf(const std::string& name) {
  for (const char* n : {"scanf", "fscanf", "sscanf", "wscanf", "fwscanf", "swscanf", "vscanf",
                        "vfscanf", "vsscanf", "scanf_s", "fscanf_s", "sscanf_s"}) {
    if (name == n || name == std::string("__isoc99_") + n)
      return true;
  }
  return false;
}

/// ferror/feof on some stream later in the function: the read is checked there.
bool checkedByStreamState(const FunctionFacts& f, const Node& call) {
  for (const Node* c : f.calls) {
    if (c->loc.offset > call.loc.offset &&
        isCallTo(c, {"ferror", "feof", "ferror_unlocked", "feof_unlocked"}))
      return true;
  }
  return false;
}

bool asksLastError(const FunctionFacts& f, const Node& call) {
  for (const Node* c : f.calls) {
    if (c->loc.offset > call.loc.offset && isCallTo(c, {"GetLastError"}))
      return true;
  }
  return false;
}

void uncheckedReturn(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    const auto it = ignoredTable().find(name);
    if (it == ignoredTable().end() || !isDiscarded(f, call))
      continue;
    // The C library's remove, not an unrelated function of the same name.
    if (name == "remove" && argCount(*call) != 1)
      continue;
    if ((name == "read" || name == "recv") && argCount(*call) < 3)
      continue;
    if ((name == "fgets" || name == "fread" || name == "fgetws") && checkedByStreamState(f, *call))
      continue;
    // `CreateMutex(...); if (GetLastError() == ...)`: a single-instance mark.
    if (name.rfind("CreateMutex", 0) == 0 && asksLastError(f, *call))
      continue;
    const Ignored& info = it->second;
    sink.report(f, *call,
                {{info.cwe},
                 info.integrity,
                 info.impact,
                 "result of '" + name + "' is ignored: " + info.consequence});
  }
}

void uncheckedScanf(const UnitFacts&, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    if (!isScanf(name) || !isDiscarded(f, call))
      continue;
    const bool fromString =
        name.find("sscanf") != std::string::npos || name.find("swscanf") != std::string::npos;
    sink.report(f, *call,
                {{252},
                 fromString ? 2 : 3,
                 fromString ? Impact::Low : Impact::Medium,
                 "result of '" + name +
                     "' is ignored: after a failed conversion the variables are not set"});
  }
}

// --- wrong checks ----------------------------------------------------------

/// How a function says that it failed.
enum class Returns {
  Pointer,
  TextOrEof,
  CharOrEof,
  Count,
  Scan,
  Size,
  Descriptor,
  ZeroOrMinus,
  Compare,
  NullHandle,
  InvalidHandle
};

const std::map<std::string, Returns>& returnsTable() {
  static const std::map<std::string, Returns> table = [] {
    std::map<std::string, Returns> t;
    for (const char* n :
         {"fgets",  "fgetws", "gets",    "fopen",   "_wfopen", "freopen", "_wfreopen",
          "fdopen", "popen",  "tmpfile", "opendir", "malloc",  "calloc",  "realloc",
          "strdup", "getenv", "strchr",  "strrchr", "strstr",  "wcschr",  "wcsstr"})
      t[n] = Returns::Pointer;
    for (const char* n : {"puts", "fputs", "fputws", "_putws"})
      t[n] = Returns::TextOrEof;
    for (const char* n : {"putchar", "fputc", "putc", "fputwc", "putwc", "putwchar"})
      t[n] = Returns::CharOrEof;
    for (const char* n : {"printf", "fprintf", "sprintf", "snprintf", "wprintf", "fwprintf",
                          "swprintf", "_snprintf", "_snwprintf"})
      t[n] = Returns::Count;
    for (const char* n : {"scanf", "fscanf", "sscanf", "wscanf", "fwscanf", "swscanf",
                          "__isoc99_scanf", "__isoc99_fscanf", "__isoc99_sscanf"})
      t[n] = Returns::Scan;
    for (const char* n : {"fread", "fwrite"})
      t[n] = Returns::Size;
    for (const char* n : {"open", "_open", "creat", "socket", "accept"})
      t[n] = Returns::Descriptor;
    for (const char* n : {"bind", "listen", "connect", "remove", "rename", "fclose", "fflush",
                          "chdir", "chroot", "setuid", "seteuid", "setgid", "setegid"})
      t[n] = Returns::ZeroOrMinus;
    for (const char* n : {"strcmp", "strncmp", "memcmp", "wcscmp", "wcsncmp", "strcasecmp",
                          "strncasecmp", "stricmp", "_stricmp", "strcoll"})
      t[n] = Returns::Compare;
    // Win32 handles: two different values say that there is none.
    for (const char* n :
         {"CreateMutexA", "CreateMutexW", "CreateEventA", "CreateEventW", "CreateSemaphoreA",
          "CreateSemaphoreW", "CreateThread", "CreateFileMappingA", "CreateFileMappingW",
          "OpenProcess", "OpenMutexA", "OpenMutexW"})
      t[n] = Returns::NullHandle;
    for (const char* n : {"CreateFileA", "CreateFileW", "CreateNamedPipeA", "CreateNamedPipeW",
                          "FindFirstFileA", "FindFirstFileW"})
      t[n] = Returns::InvalidHandle;
    return t;
  }();
  return table;
}

struct Result {
  std::string name;
  Returns returns;
  const Node* call;
};

/// The call whose result an operand of a comparison is: written directly, as
/// `(r = f())`, or through a variable that only ever holds results of `f`.
std::optional<Result> resultOf(const UnitFacts& unit, const Node* n) {
  n = stripCasts(n);
  if (n && n->kind == Kind::Binary && n->opSpelling == "=" && n->kids.size() == 2)
    n = stripCasts(n->kids[1]);
  if (n && n->kind == Kind::DeclRef) {
    const auto it = unit.writes.find(n->declId);
    if (it == unit.writes.end())
      return std::nullopt;
    const Node* call = nullptr;
    for (const Node* value : it->second) {
      const Node* v = value ? stripCasts(value) : nullptr;
      // `h = NULL;` or `fd = -1;` before the call that sets it.
      if (v && v->kind != Kind::Call) {
        const auto k = constant(unit, v);
        if (k == 0 || k == -1 || isNullConstant(v))
          continue;
      }
      if (!v || v->kind != Kind::Call || (call && calleeName(*call) != calleeName(*v)))
        return std::nullopt;
      call = v;
    }
    n = call;
  }
  if (!n || n->kind != Kind::Call)
    return std::nullopt;
  const std::string name = calleeName(*n);
  const auto entry = returnsTable().find(name);
  if (entry == returnsTable().end())
    return std::nullopt;
  return Result{name, entry->second, n};
}

std::string mirrored(const std::string& op) {
  if (op == "<")
    return ">";
  if (op == ">")
    return "<";
  if (op == "<=")
    return ">=";
  if (op == ">=")
    return "<=";
  return op;
}

bool isComparison(const std::string& op) {
  return op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=";
}

/// Every conversion of a scanf format is one that cannot fail on matching.
bool onlyTextConversions(const Node& call, size_t format) {
  const auto text = literalText(arg(call, format));
  if (!text)
    return false;
  for (size_t i = 0; i < text->size(); ++i) {
    if ((*text)[i] != '%')
      continue;
    size_t j = i + 1;
    while (j < text->size() && std::string("*0123456789lhL").find((*text)[j]) != std::string::npos)
      ++j;
    if (j >= text->size() || std::string("sc[%").find((*text)[j]) == std::string::npos)
      return false;
    i = j;
  }
  return true;
}

struct Verdict {
  std::string why;
  int integrity;
  Impact impact;
};

std::optional<Verdict> judge(const UnitFacts& unit, const Result& r, const std::string& op,
                             long long value) {
  const bool equality = op == "==" || op == "!=";
  const std::string test = "'" + r.name + "' " + op + " " + std::to_string(value);
  const auto bad = [&](const std::string& why, int integrity = 4, Impact impact = Impact::Medium) {
    return Verdict{test + ": " + why, integrity, impact};
  };
  switch (r.returns) {
  case Returns::Pointer:
    if (value == -1 && equality)
      return bad("failure is a null pointer, not EOF");
    if (value == 0 && !equality)
      return bad("failure is a null pointer; pointers are not ordered against it");
    break;
  case Returns::TextOrEof:
    if (value == 0 && equality)
      return bad("failure is EOF; success is any non-negative value");
    break;
  case Returns::CharOrEof:
    if (value == 0 && equality)
      return bad("failure is EOF, not 0");
    break;
  case Returns::Count:
    if (value == 0 && op == "==")
      return bad("an error is reported as a negative value", 2, Impact::Low);
    break;
  case Returns::Scan:
    if (value == 0 && equality)
      return bad("end of input returns EOF, which passes this test");
    if (value == -1) {
      const size_t format = r.name.find("fscanf") != std::string::npos ||
                                    r.name.find("sscanf") != std::string::npos ||
                                    r.name.find("fwscanf") != std::string::npos ||
                                    r.name.find("swscanf") != std::string::npos
                                ? 1
                                : 0;
      if (!onlyTextConversions(*r.call, format))
        return bad("a failed conversion returns less than the number of items, not EOF", 2,
                   Impact::Low);
    }
    break;
  case Returns::Size:
    if ((value == 0 && (op == "<" || op == ">=")) || value == -1)
      return bad("the count is unsigned; a short count is the failure");
    break;
  case Returns::Descriptor:
    if (value == 0 && equality)
      return bad("0 is a valid descriptor and failure is -1");
    break;
  case Returns::ZeroOrMinus:
    if ((value == 1 && equality) || (value == 0 && op == ">"))
      return bad("the function returns 0 or a failure value, never this");
    break;
  case Returns::Compare:
    break;
  case Returns::NullHandle:
    if (value == -1 && equality)
      return bad("failure is NULL, not INVALID_HANDLE_VALUE");
    break;
  case Returns::InvalidHandle:
    if (value == 0 && equality)
      return bad("failure is INVALID_HANDLE_VALUE, not NULL");
    break;
  }
  (void)unit;
  return std::nullopt;
}

struct Comparison {
  const Node* at;
  Result result;
  std::string op;
  long long value;
};

std::vector<Comparison> comparisons(const UnitFacts& unit, const FunctionFacts& f) {
  std::vector<Comparison> out;
  for (const Node* n : f.nodes) {
    if (n->kind == Kind::Unary && n->opSpelling == "!" && n->kids.size() == 1) {
      if (auto r = resultOf(unit, n->kids[0]))
        out.push_back({n, *r, "==", 0});
      continue;
    }
    if (n->kind != Kind::Binary || n->kids.size() != 2 || !isComparison(n->opSpelling))
      continue;
    for (const int side : {0, 1}) {
      const auto r = resultOf(unit, n->kids[side]);
      const Node* other = n->kids[1 - side];
      auto value = constant(unit, other);
      if (!value && isNullConstant(stripCasts(other)))
        value = 0;
      if (r && value) {
        out.push_back({n, *r, side == 0 ? n->opSpelling : mirrored(n->opSpelling), *value});
        break;
      }
    }
  }
  return out;
}

void wrongCheck(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Comparison& c : comparisons(unit, f)) {
    if (c.result.returns == Returns::Compare)
      continue;
    // `!open(...)` has no written operator to speak of; the message still fits.
    if (auto v = judge(unit, c.result, c.op, c.value))
      sink.report(f, *c.at, {{253}, v->integrity, v->impact, "wrong result check: " + v->why});
  }
}

void strcmpMagnitude(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Comparison& c : comparisons(unit, f)) {
    if (c.result.returns != Returns::Compare)
      continue;
    const bool exact = (c.op == "==" || c.op == "!=") && c.value != 0;
    const bool beyond = (c.op == ">" && c.value >= 1) || (c.op == "<" && c.value <= -1) ||
                        (c.op == ">=" && c.value > 1) || (c.op == "<=" && c.value < -1);
    if (!exact && !beyond)
      continue;
    sink.report(f, *c.at,
                {{253},
                 4,
                 Impact::Medium,
                 "'" + c.result.name + "' " + c.op + " " + std::to_string(c.value) +
                     ": only the sign of the result is specified"});
  }
}

} // namespace

bool addReturnValueCheckers(analysis::CheckerRegistry& registry) {
  bool ok = addChecker(registry, "KGM-API-008", "UNCHECKED_RETURN", "api", 3, Impact::Medium,
                       uncheckedReturn);
  ok = addChecker(registry, "KGM-API-003", "SCANF_RETURN_UNCHECKED", "api", 3, Impact::Medium,
                  uncheckedScanf) &&
       ok;
  ok = addChecker(registry, "KGM-API-009", "WRONG_RETURN_CHECK", "api", 4, Impact::Medium,
                  wrongCheck) &&
       ok;
  ok = addChecker(registry, "KGM-API-002", "STRCMP_RETURN_VALUE", "api", 4, Impact::Medium,
                  strcmpMagnitude) &&
       ok;
  return ok;
}

} // namespace kagami::checkers
