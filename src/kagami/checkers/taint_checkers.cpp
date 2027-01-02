// src/kagami/checkers/taint_checkers.cpp — KGM-TNT-001..010 and KGM-INT-004.
//
// The engine says which memory and which numbers hold data from outside
// (engine/taint.h); what conditions of the path showed about them removes the
// claim.

#include "checkers/taint_checkers.h"

#include "checkers/path_values.h"
#include "checkers/taint_values.h"
#include "engine/buffers.h"
#include "engine/models.h"
#include "midend/int_type.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <iterator>
#include <map>
#include <string_view>

namespace kagami::checkers {

using engine::Taint;
using engine::Value;
using K = ir::Node::Kind;

namespace {

/// Sizes and counts above this are no longer small by their type alone.
constexpr long long kSmall = 0xFFFF;

/// Arguments of one function that are sinks; `rest`: every one from `first`.
struct Sink {
  std::string_view name;
  int first, second = -1;
  bool rest = false;
};

bool isPointerArg(const engine::CallEvent& event, size_t i) {
  return i < event.args.size() &&
         (event.args[i].kind == Value::Kind::Addr || event.args[i].kind == Value::Kind::Aggregate ||
          event.args[i].kind == Value::Kind::Sym);
}

struct Finding {
  int cwe;
  std::string what; ///< "reaches the command line of system()"
  int integrity = 3;
};

void reportAt(engine::Context& context, analysis::Defect defect, const Taint& taint,
              const engine::CallEvent& event, size_t i, const Finding& finding,
              std::vector<int> more = {}) {
  if (context.incomplete())
    return; // the check may be among the statements that are missing
  const ir::Node* arg = argumentOf(event, i);
  engine::Context::Report r;
  r.defect = std::move(defect);
  r.defect.integrity = finding.integrity;
  r.sink = event.node;
  r.cause = arg;
  r.eventKind = "sink";
  r.symbol = textOf(arg);
  if (arg)
    r.decls = declsOf(*arg);
  r.decls.insert(r.decls.end(), more.begin(), more.end());
  describeSource(r, taint, finding.what);
  context.report(std::move(r));
}

/// Text from outside, unexamined by this path, in a sink argument. Returns the
/// argument (-1: none).
int taintedArgument(engine::Context& context, const engine::CallEvent& event,
                    std::initializer_list<Sink> sinks, Taint& out) {
  for (const Sink& sink : sinks) {
    if (sink.name != event.name)
      continue;
    for (size_t i = 0; i < event.args.size(); ++i) {
      const bool wanted =
          sink.rest ? i >= static_cast<size_t>(sink.first)
                    : i == static_cast<size_t>(sink.first) || i == static_cast<size_t>(sink.second);
      if (!wanted || !isPointerArg(event, i))
        continue;
      const auto taint = externalText(context, event.args[i]);
      if (!taint || taint->has(Taint::kText))
        continue;
      out = *taint;
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool fromCommandLine(const Taint& t) { return t.source && t.source->kind == K::ParmVar; }

/// The program a call starts is named in the source and is no interpreter: it
/// reads what follows its name as data, which runs no commands.
bool fixedProgram(const engine::CallEvent& event) {
  const bool exec = event.name.rfind("exec", 0) == 0 || event.name.rfind("_exec", 0) == 0 ||
                    event.name.rfind("_wexec", 0) == 0;
  if (!exec && event.name.find("spawn") == std::string::npos)
    return false;
  const ir::Node* n = argumentOf(event, exec ? 0 : 1);
  while (n && n->kind != K::StringLiteral && n->kids.size() >= 1 &&
         (n->kind == K::Cast || n->kind == K::ParenExpr || n->kind == K::Unexposed))
    n = n->kids.back();
  if (!n || n->kind != K::StringLiteral)
    return false;
  std::string name = n->stringValue;
  const size_t from = name.find('"'), to = name.rfind('"');
  if (from == std::string::npos || to <= from)
    return false;
  name = name.substr(from + 1, to - from - 1);
  name = name.substr(name.find_last_of("/\\") + 1);
  std::transform(name.begin(), name.end(), name.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
    name.resize(name.size() - 4);
  static constexpr std::string_view interpreters[] = {
      "sh",      "bash", "dash",       "zsh",  "ksh",    "csh",     "tcsh", "fish",
      "busybox", "cmd",  "powershell", "pwsh", "python", "python3", "perl", "ruby",
      "php",     "node", "env",        "sudo", "su",     "nohup",   "nice", "xargs"};
  return std::find(std::begin(interpreters), std::end(interpreters), name) ==
         std::end(interpreters);
}

const ir::Type* typeThrough(const ir::Node* n) {
  while (n && !n->type && n->kids.size() == 1)
    n = n->kids.front();
  return n ? n->type : nullptr;
}

/// The class of the object a member function is called on.
std::string receiverClass(const engine::CallEvent& event) {
  const ir::Node* callee = event.node->kids.empty() ? nullptr : event.node->kids.front();
  while (callee && callee->kind != K::MemberRef && callee->kids.size() == 1)
    callee = callee->kids.front();
  const ir::Type* t = callee && !callee->kids.empty() ? typeThrough(callee->kids.front()) : nullptr;
  return t ? t->spelling : std::string();
}

/// The elements from `pointer` to the end of its object; `library`: as a
/// library function may run over it (over the rows of an array of arrays).
std::optional<long long> room(const engine::Context& context, const Value& pointer,
                              long long element, bool library = true) {
  if (!element)
    return std::nullopt;
  auto m = engine::memoryAt(context, pointer, element);
  if (m && library)
    m = engine::wholeArray(context, *m);
  if (!m || !m->sized || !m->size.hi || !m->offset.exact() || (m->overlapped && library))
    return std::nullopt;
  return (*m->size.hi - *m->offset.lo) / element;
}

/// The block was made by a call given what the length is computed from
/// (`p = wrapper(n * 12)`): nothing says it is shorter than the length.
bool sizedFrom(const engine::Context& context, const Value& pointer, const ir::Node& length) {
  const ir::Node* made = nullptr;
  if (const auto m = engine::memoryAt(context, pointer, 1))
    made = m->allocation;
  if (!made) {
    engine::SymId sym = pointer.isSym() ? pointer.id : 0;
    if (pointer.kind == Value::Kind::Addr) {
      const engine::Region region = context.universe().get(pointer.id);
      if (region.kind == engine::RegionKind::Pointee)
        sym = static_cast<engine::SymId>(region.key);
    }
    if (sym)
      made = context.universe().sym(sym).source;
  }
  if (!made || made->kind != K::Call)
    return false;
  std::vector<int> size;
  for (size_t i = 1; i < made->kids.size(); ++i) {
    const std::vector<int> decls = declsOf(*made->kids[i]);
    size.insert(size.end(), decls.begin(), decls.end());
  }
  const std::vector<int> read = declsOf(length);
  return !read.empty() && std::all_of(read.begin(), read.end(), [&](int d) {
    return std::find(size.begin(), size.end(), d) != size.end();
  });
}

long long pointeeSize(const ir::Node* expr) {
  while (expr && expr->kind == K::Cast && !expr->kids.empty())
    expr = expr->kids.back();
  const ir::Type* t = typeThrough(expr);
  const ir::Type* to = !t ? nullptr : t->pointee ? t->pointee : t->elementType;
  return to && to->sizeBytes ? to->sizeBytes : 1;
}

} // namespace

// ---------------------------------------------------------------------------
// Injection
// ---------------------------------------------------------------------------

void FormatStringChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  struct Printer {
    std::string_view name;
    int format;
    bool forwards; ///< takes a va_list
  };
  static constexpr Printer printers[] = {
      {"printf", 0, false},     {"wprintf", 0, false},   {"fprintf", 1, false},
      {"fwprintf", 1, false},   {"dprintf", 1, false},   {"sprintf", 1, false},
      {"snprintf", 2, false},   {"_snprintf", 2, false}, {"swprintf", 2, false},
      {"_snwprintf", 2, false}, {"printf_s", 0, false},  {"fprintf_s", 1, false},
      {"sprintf_s", 2, false},  {"_printf_p", 0, false}, {"asprintf", 1, false},
      {"syslog", 1, false},     {"vprintf", 0, true},    {"vwprintf", 0, true},
      {"vfprintf", 1, true},    {"vfwprintf", 1, true},  {"vsprintf", 1, true},
      {"vsnprintf", 2, true},   {"_vsnprintf", 2, true}, {"vswprintf", 2, true},
      {"_vsnwprintf", 2, true}, {"vsyslog", 1, true},    {"err", 1, false},
      {"errx", 1, false},       {"warn", 0, false},      {"warnx", 0, false}};
  for (const Printer& p : printers) {
    size_t at = static_cast<size_t>(p.format);
    if (p.name != event.name || at >= event.args.size())
      continue;
    // MSVC's swprintf has no size before the format.
    if ((event.name == "swprintf" || event.name == "_snwprintf") && at == 2) {
      const ir::Type* second = typeThrough(argumentOf(event, 1));
      if (second && second->canonicalKind == ir::Type::Kind::Pointer)
        at = 1;
    }
    const Value format = event.args[at];
    if (const auto taint = externalText(context, format)) {
      if (!taint->has(Taint::kText))
        reportAt(context, defect(134, "FIO30-C"), *taint, event, at,
                 {134, "is used as the format of " + event.name + "()"});
      return;
    }
    // A format that is all there is to print, from a place nothing is known
    // about: probably meant as text. A static function's callers are in this
    // file, so there the place is not unknown.
    static constexpr std::string_view plain[] = {"printf", "wprintf", "fprintf", "fwprintf",
                                                 "syslog"};
    if (p.forwards || event.args.size() != at + 1 || !format.isSym() || context.incomplete() ||
        std::find(std::begin(plain), std::end(plain), event.name) == std::end(plain) ||
        context.function().isInternal)
      return;
    const ir::Node* expr = argumentOf(event, at);
    while (expr &&
           (expr->kind == K::Cast || expr->kind == K::ParenExpr || expr->kind == K::Unexposed) &&
           !expr->kids.empty())
      expr = expr->kids.back();
    if (!expr || expr->kind != K::DeclRef)
      return;
    bool parameter = false;
    for (const ir::Node* k : context.function().kids)
      parameter = parameter || (k && k->kind == K::ParmVar && k->declId == expr->declId);
    if (!parameter)
      return;
    engine::Context::Report r;
    r.defect = defect(134, "FIO30-C");
    r.defect.integrity = 2;
    r.defect.impact = analysis::Impact::Medium;
    r.defect.notes.push_back("the format of " + event.name + "() is the parameter '" + expr->name +
                             "', of unknown origin, and nothing else is printed");
    r.sink = event.node;
    r.cause = argumentOf(event, at); // the same report as with input seen to arrive
    r.eventKind = "sink";
    r.symbol = expr->name;
    r.decls = {expr->declId};
    context.report(std::move(r));
    return;
  }
}

void CommandInjectionChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  if (fixedProgram(event))
    return;
  Taint taint;
  const int i = taintedArgument(context, event,
                                {{"system", 0},
                                 {"_wsystem", 0},
                                 {"popen", 0},
                                 {"_popen", 0},
                                 {"_wpopen", 0},
                                 {"wpopen", 0},
                                 {"WinExec", 0},
                                 {"ShellExecuteA", 2, 3},
                                 {"ShellExecuteW", 2, 3},
                                 {"CreateProcessA", 0, 1},
                                 {"CreateProcessW", 0, 1},
                                 {"posix_spawn", 1, 4},
                                 {"posix_spawnp", 1, 4},
                                 {"execl", 0, -1, true},
                                 {"execlp", 0, -1, true},
                                 {"execle", 0, -1, true},
                                 {"execv", 0, -1, true},
                                 {"execvp", 0, -1, true},
                                 {"execve", 0, -1, true},
                                 {"execvpe", 0, -1, true},
                                 {"_execl", 0, -1, true},
                                 {"_execlp", 0, -1, true},
                                 {"_execle", 0, -1, true},
                                 {"_execv", 0, -1, true},
                                 {"_execvp", 0, -1, true},
                                 {"_execve", 0, -1, true},
                                 {"_execvpe", 0, -1, true},
                                 {"_wexecl", 0, -1, true},
                                 {"_wexeclp", 0, -1, true},
                                 {"_wexecv", 0, -1, true},
                                 {"_wexecvp", 0, -1, true},
                                 {"_spawnl", 1, -1, true},
                                 {"_spawnlp", 1, -1, true},
                                 {"_spawnle", 1, -1, true},
                                 {"_spawnv", 1, -1, true},
                                 {"_spawnvp", 1, -1, true},
                                 {"_spawnve", 1, -1, true},
                                 {"_wspawnl", 1, -1, true},
                                 {"_wspawnlp", 1, -1, true},
                                 {"_wspawnv", 1, -1, true},
                                 {"_wspawnvp", 1, -1, true},
                                 {"spawnl", 1, -1, true},
                                 {"spawnlp", 1, -1, true},
                                 {"spawnv", 1, -1, true},
                                 {"spawnvp", 1, -1, true}},
                                taint);
  if (i >= 0)
    reportAt(context, defect(78, "ENV33-C"), taint, event, i,
             {78, "reaches the command run by " + event.name + "()"});
}

void PathTraversalChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  const bool stream =
      event.name.rfind("new:", 0) == 0
          ? event.name.find("fstream") != std::string::npos
          : event.name == ".open" && receiverClass(event).find("fstream") != std::string::npos;
  Taint taint;
  int i = -1;
  if (stream) {
    if (!event.args.empty()) {
      if (const auto t = externalText(context, event.args[0]); t && !t->has(Taint::kText)) {
        taint = *t;
        i = 0;
      }
    }
  } else {
    i = taintedArgument(
        context, event,
        {{"fopen", 0},        {"_wfopen", 0},     {"fopen_s", 1},      {"_wfopen_s", 1},
         {"freopen", 0},      {"open", 0},        {"_open", 0},        {"_wopen", 0},
         {"creat", 0},        {"openat", 1},      {"opendir", 0},      {"unlink", 0},
         {"_unlink", 0},      {"_wunlink", 0},    {"remove", 0},       {"_wremove", 0},
         {"rename", 0, 1},    {"_wrename", 0, 1}, {"rmdir", 0},        {"mkdir", 0},
         {"chdir", 0},        {"chmod", 0},       {"CreateFileA", 0},  {"CreateFileW", 0},
         {"DeleteFileA", 0},  {"DeleteFileW", 0}, {"MoveFileA", 0, 1}, {"MoveFileW", 0, 1},
         {"CopyFileA", 0, 1}, {"CopyFileW", 0, 1}},
        taint);
  }
  // Whoever starts a program names its files.
  if (i >= 0 && !fromCommandLine(taint))
    reportAt(context, defect(22, "FIO02-C"), taint, event, i,
             {22, "names the file given to " +
                      (stream ? std::string("a file stream") : event.name + "()")});
}

void SqlInjectionChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  Taint taint;
  const int i = taintedArgument(context, event,
                                {{"sqlite3_exec", 1},
                                 {"sqlite3_prepare", 1},
                                 {"sqlite3_prepare_v2", 1},
                                 {"sqlite3_prepare_v3", 1},
                                 {"mysql_query", 1},
                                 {"mysql_real_query", 1},
                                 {"PQexec", 1},
                                 {"PQexecParams", 1},
                                 {"SQLExecDirect", 1},
                                 {"SQLExecDirectA", 1},
                                 {"SQLExecDirectW", 1},
                                 {"SQLPrepare", 1},
                                 {"SQLPrepareA", 1},
                                 {"SQLPrepareW", 1}},
                                taint);
  if (i >= 0)
    reportAt(context, defect(89, "IDS00-J"), taint, event, i,
             {89, "is part of the statement given to " + event.name + "()"});
}

void LdapInjectionChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  Taint taint;
  const int i = taintedArgument(context, event,
                                {{"ldap_search", 3},
                                 {"ldap_search_s", 3},
                                 {"ldap_search_ext", 3},
                                 {"ldap_search_ext_s", 3},
                                 {"ldap_searchA", 3},
                                 {"ldap_searchW", 3},
                                 {"ldap_search_sA", 3},
                                 {"ldap_search_sW", 3},
                                 {"ldap_search_ext_sA", 3},
                                 {"ldap_search_ext_sW", 3}},
                                taint);
  if (i >= 0)
    reportAt(context, defect(90), taint, event, i,
             {90, "is part of the filter given to " + event.name + "()"});
}

void LibraryPathChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  Taint taint;
  int i = taintedArgument(context, event,
                          {{"dlopen", 0},
                           {"LoadLibraryA", 0},
                           {"LoadLibraryW", 0},
                           {"LoadLibraryExA", 0},
                           {"LoadLibraryExW", 0},
                           {"SetDllDirectoryA", 0},
                           {"SetDllDirectoryW", 0}},
                          taint);
  if (i >= 0) {
    analysis::Defect d = defect(114);
    d.taxonomy.cwe.push_back(427);
    reportAt(context, std::move(d), taint, event, i,
             {114, "names the library loaded by " + event.name + "()"});
    return;
  }
  i = taintedArgument(context, event,
                      {{"setenv", 0, 1},
                       {"putenv", 0},
                       {"_putenv", 0},
                       {"_wputenv", 0},
                       {"SetEnvironmentVariableA", 0, 1},
                       {"SetEnvironmentVariableW", 0, 1}},
                      taint);
  if (i >= 0) {
    analysis::Defect d = defect(427, "ENV03-C");
    d.taxonomy.cwe.push_back(426);
    reportAt(context, std::move(d), taint, event, i,
             {427, "is put into the environment by " + event.name + "()"});
  }
}

void ConfigControlChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  Taint taint;
  int i = taintedArgument(context, event,
                          {{"sethostname", 0},
                           {"setdomainname", 0},
                           {"SetComputerNameA", 0},
                           {"SetComputerNameW", 0},
                           {"SetComputerNameExA", 1},
                           {"SetComputerNameExW", 1}},
                          taint);
  if (event.name == "sethostid" && !event.args.empty()) {
    if (const auto t = externalValue(context, event.args[0]); t && !t->has(Taint::kChecks)) {
      taint = *t;
      i = 0;
    }
  }
  if (i >= 0)
    reportAt(context, defect(15), taint, event, i,
             {15, "sets a setting of the system through " + event.name + "()"});
}

// ---------------------------------------------------------------------------
// Sizes, indices and unbounded copies
// ---------------------------------------------------------------------------

namespace {

/// A call that moves as much as an argument says (engine/models.h).
struct Moved {
  int to, from; ///< pointer arguments (-1: none)
  int size, count;
};

std::optional<Moved> movedBy(const std::string& name) {
  const engine::TransferModel* t = engine::findTransfer(name);
  if (!t || t->count < 0)
    return std::nullopt;
  using T = engine::Transfer;
  switch (t->op) {
  case T::Copy:
    return Moved{t->dst, t->src, t->count, -1};
  case T::Fill:
  case T::StrNCopy:
  case T::StrNCat:
  case T::StrLCopy:
  case T::StrLCat:
  case T::FormatN:
  case T::Line:
  case T::Read:
    return Moved{t->dst, -1, t->count, -1};
  case T::ReadItems:
    return Moved{t->dst, -1, t->count, t->times};
  case T::Write:
    return Moved{-1, t->src, t->count, -1};
  case T::WriteItems:
    return Moved{-1, t->src, t->count, t->times};
  default:
    return std::nullopt;
  }
}

/// Writes its whole source: the string copies and sprintf.
bool copiesAll(const std::string& name) {
  if (name == "vsprintf") // its values are not seen
    return true;
  const engine::TransferModel* t = engine::findTransfer(name);
  return t && (t->op == engine::Transfer::StrCopy || t->op == engine::Transfer::StrCat ||
               t->op == engine::Transfer::Format);
}

/// A buffer the function was given: how long it is, only its caller knows.
bool givenBytes(const engine::Context& context, const engine::CallEvent& event, size_t i) {
  if (!isPointerArg(event, i) || pointeeSize(argumentOf(event, i)) != 1)
    return false;
  const auto m = engine::memoryAt(context, event.args[i], 1);
  return m && !m->sized && m->object &&
         context.universe().get(context.universe().rootOf(m->object)).kind ==
             engine::RegionKind::Pointee;
}

/// A length read from input that the path has not compared with anything, and
/// which may be more than a byte counts.
std::optional<Taint> neverCompared(const engine::Context& context, const Value& v) {
  const auto t = externalValue(context, v);
  if (!t || t->has(Taint::kLow | Taint::kHigh | Taint::kZero | Taint::kByte | Taint::kCharacter))
    return std::nullopt;
  const Reach r = reachOf(context, v);
  return r.hi && *r.hi > 0xFF ? t : std::nullopt;
}

/// Data whose length nothing limits, or limits to more than `capacity`.
bool mayNotFit(const Taint& t, long long capacity) {
  return !t.has(Taint::kLength) && (!t.maxLength || t.maxLength >= capacity);
}

} // namespace

void UntrustedCopyChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  const std::string& name = event.name;
  const size_t args = event.args.size();
  if (const auto moved = movedBy(name)) {
    const Moved& t = *moved;
    if (static_cast<size_t>(t.size) >= args ||
        (t.count >= 0 && static_cast<size_t>(t.count) >= args))
      return;
    for (const int at : {t.size, t.count}) {
      if (at < 0)
        continue;
      const Value size = event.args[at];
      const auto taint = externalValue(context, size);
      if (!taint || taint->has(Taint::kHigh))
        continue;
      const Reach r = reachOf(context, size);
      if (!r.hi)
        continue;
      bool over = false;
      std::optional<long long> smallest;
      for (const int p : {t.to, t.from}) {
        if (p < 0 || static_cast<size_t>(p) >= args)
          continue;
        const auto n = room(context, event.args[p], pointeeSize(argumentOf(event, p)));
        if (n && (!smallest || *n < *smallest))
          smallest = n;
      }
      over = smallest ? *r.hi > *smallest : *r.hi > kSmall;
      const ir::Node* length = argumentOf(event, at);
      for (const int p : {t.to, t.from}) {
        if (over && !smallest && p >= 0 && static_cast<size_t>(p) < args && length &&
            sizedFrom(context, event.args[p], *length))
          over = false;
      }
      // `memcpy(out, in, n)` with `in` given and `n` never looked at: whatever
      // `out` holds, `in` may be shorter.
      if (!over && t.from >= 0 && static_cast<size_t>(t.from) < args &&
          givenBytes(context, event, t.from) && neverCompared(context, size)) {
        analysis::Defect d = defect(787);
        d.taxonomy.cwe = {125, 126};
        reportAt(context, std::move(d), *taint, event, at,
                 {125, "is how much " + name + "() reads, and was compared with nothing"});
        return;
      }
      if (!over)
        continue;
      analysis::Defect d = defect(787);
      d.taxonomy.cwe = {t.to >= 0 ? 787 : 125, 120};
      reportAt(context, std::move(d), *taint, event, at,
               {787, "is the length given to " + name + "() without an upper bound check"});
      return;
    }
    return;
  }

  // Copies that stop only at the end of the text.
  if (copiesAll(name) && args >= 2) {
    const auto capacity = room(context, event.args[0], pointeeSize(argumentOf(event, 0)));
    if (!capacity)
      return;
    // A precision ("%.8s") limits what a conversion writes.
    const engine::TransferModel* model = engine::findTransfer(name);
    if (!model || model->op == engine::Transfer::Format) {
      const ir::Node* format = argumentOf(event, 1);
      while (format && format->kind != K::StringLiteral && !format->kids.empty())
        format = format->kids.back();
      if (format && format->stringValue.find("%.") != std::string::npos)
        return;
    }
    for (size_t i = 1; i < args; ++i) {
      if (!isPointerArg(event, i))
        continue;
      const auto taint = externalText(context, event.args[i]);
      if (!taint || !mayNotFit(*taint, *capacity))
        continue;
      analysis::Defect d = defect(120, "STR31-C");
      d.taxonomy.cwe.push_back(787);
      reportAt(context, std::move(d), *taint, event, i,
               {120, "is copied by " + name + "() into a buffer of " + std::to_string(*capacity) +
                         " without a length check"});
      return;
    }
    return;
  }

  // `send(ctx, data, length)`: a buffer and how far it reaches, to code that
  // is not there to check it.
  if (!event.defined && !engine::findTransfer(name)) {
    for (size_t i = 0; i + 1 < args; ++i) {
      if (!givenBytes(context, event, i))
        continue;
      const auto taint = neverCompared(context, event.args[i + 1]);
      if (!taint)
        continue;
      analysis::Defect d = defect(787);
      d.taxonomy.cwe = {125, 126};
      reportAt(context, std::move(d), *taint, event, i + 1,
               {125, "is the length given to " + name +
                         "() beside a buffer, and was compared with nothing"});
      return;
    }
  }

  // "%s" without a width.
  for (const size_t i : engine::unboundedTextOutputs(event)) {
    if (i >= args || !room(context, event.args[i], pointeeSize(argumentOf(event, i))))
      continue;
    Taint taint;
    taint.source = event.node;
    taint.flags = Taint::kExternal;
    if (name.rfind("sscanf", 0) == 0 || name.rfind("swscanf", 0) == 0) {
      const auto input = args ? externalText(context, event.args[0]) : std::nullopt;
      const auto capacity = room(context, event.args[i], pointeeSize(argumentOf(event, i)));
      if (!input || !mayNotFit(*input, *capacity))
        continue;
      taint = *input;
    }
    analysis::Defect d = defect(120, "STR31-C");
    d.taxonomy.cwe.push_back(787);
    reportAt(context, std::move(d), taint, event, i,
             {120, "is written by " + name + "() into a fixed buffer without a field width"});
    return;
  }
}

void UntrustedCopyChecker::onIndex(engine::Context& context, const engine::IndexEvent& event) {
  if (!event.access || context.incomplete())
    return;
  const auto taint = externalValue(context, event.index);
  if (!taint)
    return;
  const ir::Node& n = *event.node;
  if (n.kids.size() < 2 || !n.type || !n.type->sizeBytes)
    return;
  const auto capacity = room(context, event.pointer, n.type->sizeBytes, false);
  // Character classification tables and the like.
  if (!capacity && taint->has(Taint::kByte | Taint::kCharacter))
    return;
  const Reach r = reachOf(context, event.index);
  const bool over =
      !taint->has(Taint::kHigh) && r.hi && (capacity ? *r.hi >= *capacity : *r.hi > kSmall);
  const bool under =
      !taint->has(Taint::kLow) && r.lo && *r.lo < 0 && (capacity || taint->has(Taint::kHigh));
  if (!over && !under)
    return;
  const ir::Node* index = n.kids[1];
  if (const ir::Type* t = typeThrough(index); t && (t->isPointer || t->arraySize))
    index = n.kids[0]; // i[a]
  engine::Context::Report report;
  report.defect = defect(129, "ARR30-C");
  report.defect.taxonomy.cwe.push_back(over ? 787 : 124);
  report.sink = event.node;
  report.cause = index;
  report.eventKind = "sink";
  report.symbol = textOf(index);
  report.value = r.str();
  report.decls = declsOf(n);
  describeSource(report, *taint,
                 "indexes a buffer without " + std::string(over ? "an upper" : "a lower") +
                     " bound check");
  context.report(std::move(report));
}

/// `*(t + o)`, `q += o; *q`, `memcpy(d, t + o, n)`: an offset from outside
/// moved a pointer which is then used.
void UntrustedCopyChecker::onDeref(engine::Context& context, const engine::DerefEvent& event) {
  if (context.incomplete() || !event.node)
    return;
  Value pointer = event.pointer;
  for (int depth = 0; pointer.isSym() && depth < 4; ++depth) {
    const engine::SymInfo& info = context.universe().sym(pointer.id);
    if (!info.pointer || info.op != "+" || info.args.size() != 2 || info.step <= 0)
      return;
    const Value base = info.args[0], offset = info.args[1];
    const long long step = info.step;
    const auto taint = externalValue(context, offset);
    if (!taint || taint->has(Taint::kByte | Taint::kCharacter)) {
      pointer = base;
      continue;
    }
    const auto capacity = room(context, base, step, false);
    const Reach r = reachOf(context, offset);
    const bool over =
        !taint->has(Taint::kHigh) && r.hi && (capacity ? *r.hi >= *capacity : *r.hi > kSmall);
    // Whether a number that only looks like input can be negative is not
    // enough to say where a pointer goes.
    const bool under = !taint->has(Taint::kLow | Taint::kGuessed) && r.lo && *r.lo < 0 &&
                       (capacity || taint->has(Taint::kHigh));
    if (!over && !under)
      return;
    engine::Context::Report report;
    report.defect = defect(129, "ARR30-C");
    report.defect.taxonomy.cwe.push_back(over ? 787 : 124);
    report.sink = event.node;
    report.cause = event.node;
    report.eventKind = "sink";
    report.symbol = event.name;
    report.value = r.str();
    report.decls = event.decls;
    describeSource(report, *taint,
                   "moves the pointer '" + event.name + "' without " +
                       (over ? "an upper" : "a lower") + " bound check");
    context.report(std::move(report));
    return;
  }
}

// ---------------------------------------------------------------------------
// Allocation and work
// ---------------------------------------------------------------------------

namespace {

/// The number is computed by a multiplication.
bool multiplied(const engine::Context& context, Value v) {
  for (int depth = 0; v.isSym() && depth < 4; ++depth) {
    const engine::SymInfo& info = context.universe().sym(v.id);
    if (info.op == "*")
      return true;
    if (info.op.rfind("cast", 0) != 0 || info.args.size() != 1)
      break;
    v = info.args[0];
  }
  return false;
}

std::optional<Taint> unlimited(const engine::Context& context, const Value& v) {
  const auto taint = externalValue(context, v);
  if (!taint || taint->has(Taint::kHigh))
    return std::nullopt;
  const Reach r = reachOf(context, v);
  if (!r.above && (!r.hi || *r.hi <= kSmall))
    return std::nullopt;
  return taint;
}

void allocation(engine::Context& context, analysis::Defect d, const ir::Node* node,
                const ir::Node* expr, const Value& size) {
  const auto taint = unlimited(context, size);
  if (!taint || context.incomplete())
    return;
  const bool product = multiplied(context, size);
  d.taxonomy.cwe = {789, product ? 680 : 770};
  engine::Context::Report r;
  r.defect = std::move(d);
  r.sink = node;
  r.cause = expr;
  r.eventKind = "sink";
  r.symbol = textOf(expr);
  if (expr)
    r.decls = declsOf(*expr);
  describeSource(r, *taint,
                 product ? "is multiplied into an allocation size without an upper bound check"
                         : "is an allocation size without an upper bound check");
  context.report(std::move(r));
}

} // namespace

void AllocationSizeChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  static constexpr Sink sinks[] = {
      {"malloc", 0},        {"realloc", 1},   {"calloc", 0, 1},        {"alloca", 0},
      {"_alloca", 0},       {"_malloca", 0},  {"__builtin_alloca", 0}, {"valloc", 0},
      {"aligned_alloc", 1}, {"HeapAlloc", 2}, {"VirtualAlloc", 1},     {"LocalAlloc", 1},
      {"GlobalAlloc", 1},   {"kmalloc", 0}};
  const auto at = [&](int i) {
    if (i >= 0 && static_cast<size_t>(i) < event.args.size())
      allocation(context, defect(789), event.node, argumentOf(event, i), event.args[i]);
  };
  for (const Sink& sink : sinks) {
    if (sink.name == event.name) {
      at(sink.first);
      at(sink.second);
      return;
    }
  }
  if ((event.name == ".resize" || event.name == ".reserve") &&
      receiverClass(event).find("std::") != std::string::npos)
    at(0);
}

void AllocationSizeChecker::onSize(engine::Context& context, const engine::SizeEvent& event) {
  const bool vla = event.node->kind == K::Var;
  allocation(context, defect(789, vla ? "ARR32-C" : "MEM05-C"), event.node, event.expr, event.size);
}

void UnboundedWorkChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  static constexpr std::string_view sleeps[] = {"sleep", "usleep", "Sleep", "SleepEx"};
  if (std::find(std::begin(sleeps), std::end(sleeps), event.name) == std::end(sleeps) ||
      event.args.empty())
    return;
  const auto taint = unlimited(context, event.args[0]);
  if (!taint)
    return;
  analysis::Defect d = defect(400);
  reportAt(context, std::move(d), *taint, event, 0,
           {400, "is the time " + event.name + "() waits, without an upper bound check"});
}

namespace {

const ir::Node* bare(const ir::Node* n) {
  while (n && !n->kids.empty() &&
         (n->kind == K::Cast || n->kind == K::ParenExpr || n->kind == K::Unexposed))
    n = n->kids.back();
  return n;
}

bool refersTo(const ir::Node* n, int declId) {
  n = bare(n);
  return n && n->kind == K::DeclRef && n->declId == declId;
}

bool constantAtLeast(const ir::Node* n, long long min) {
  n = bare(n);
  return n && n->kind == K::IntegerLiteral && n->intValue && *n->intValue >= min;
}

/// `a >>= 1`, `v /= 10`, `x &= x - 1`: the variable shrinks by a factor, or
/// loses a bit, and reaches its end within the width of its type.
bool shrinks(const ir::Node& n, int declId) {
  if (n.kind == K::Binary && n.kids.size() == 2 && refersTo(n.kids[0], declId)) {
    const std::string& op = n.opSpelling;
    if ((op == "/=" && constantAtLeast(n.kids[1], 2)) ||
        (op == ">>=" && constantAtLeast(n.kids[1], 1)))
      return true;
    const ir::Node* v = bare(n.kids[1]);
    if (op == "&=" || op == "=") {
      if (!v || v->kind != K::Binary || v->kids.size() != 2)
        return false;
      if (op == "&=")
        return v->opSpelling == "-" && refersTo(v->kids[0], declId) &&
               constantAtLeast(v->kids[1], 1);
      return refersTo(v->kids[0], declId) &&
             ((v->opSpelling == "/" && constantAtLeast(v->kids[1], 2)) ||
              (v->opSpelling == ">>" && constantAtLeast(v->kids[1], 1)));
    }
  }
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [&](const ir::Node* k) { return k && shrinks(*k, declId); });
}

bool readsInput(const ir::Node& n) {
  if (n.kind == K::Call && !n.kids.empty()) {
    const ir::Node* callee = bare(n.kids.front());
    static constexpr std::string_view readers[] = {
        "fread", "fgets", "fgetws",  "read",     "recv",   "recvfrom", "scanf",   "fscanf",
        "getc",  "fgetc", "getchar", "getwchar", "fgetwc", "getline",  "getdelim"};
    if (callee &&
        std::find(std::begin(readers), std::end(readers), callee->name) != std::end(readers))
      return true;
  }
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [](const ir::Node* k) { return k && readsInput(*k); });
}

bool leaves(const ir::Node& n) {
  if (n.kind == K::Break || n.kind == K::Return || n.kind == K::Goto || n.kind == K::Throw)
    return true;
  return std::any_of(n.kids.begin(), n.kids.end(),
                     [](const ir::Node* k) { return k && leaves(*k); });
}

/// The loop ends without its bound: one side of the comparison shrinks by a
/// factor, or the loop stops when the input does.
bool endsByItself(const ir::Node& loop, const ir::Node& comparison) {
  for (const ir::Node* side : comparison.kids) {
    for (const int declId : declsOf(*side)) {
      if (shrinks(loop, declId))
        return true;
    }
  }
  if (loop.kids.empty())
    return false;
  // Read in the head, the input ends the loop; read in the body, a way out
  // there does.
  const auto body = std::prev(loop.kids.end());
  return std::any_of(loop.kids.begin(), body,
                     [](const ir::Node* k) { return k && readsInput(*k); }) ||
         (*body && readsInput(**body) && leaves(**body));
}

} // namespace

void UnboundedWorkChecker::onOperator(engine::Context& context,
                                      const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  if (!event.loop || !n || n->kids.size() != 2 || context.incomplete())
    return;
  const bool below = n->opSpelling == "<" || n->opSpelling == "<=";
  if (!below && n->opSpelling != ">" && n->opSpelling != ">=")
    return;
  const auto taint = unlimited(context, below ? event.rhs : event.lhs);
  // How often a loop runs is little to say of a number that only looks like
  // input; what the loop does with it has checks of its own.
  if (!taint || taint->has(Taint::kGuessed) || endsByItself(*event.loop, *n))
    return;
  const ir::Node* bound = n->kids[below ? 1 : 0];
  engine::Context::Report r;
  r.defect = defect(606);
  r.defect.taxonomy.cwe.push_back(400);
  r.sink = n;
  r.cause = bound;
  r.eventKind = "sink";
  r.symbol = textOf(bound);
  r.decls = declsOf(*bound);
  describeSource(r, *taint, "bounds a loop without an upper bound check");
  context.report(std::move(r));
}

// ---------------------------------------------------------------------------
// Negative sizes
// ---------------------------------------------------------------------------

void SignExtensionChecker::onCall(engine::Context& context, const engine::CallEvent& event) {
  // Unsigned sizes: of allocations, and of the calls that move memory.
  static constexpr Sink sinks[] = {{"malloc", 0},        {"realloc", 1}, {"calloc", 0, 1},
                                   {"alloca", 0},        {"_alloca", 0}, {"__builtin_alloca", 0},
                                   {"aligned_alloc", 1}, {"strncmp", 2}};
  std::vector<Sink> sized(std::begin(sinks), std::end(sinks));
  if (const engine::TransferModel* t = engine::findTransfer(event.name);
      t && t->count >= 0 && t->op != engine::Transfer::Line) // fgets takes an int
    sized = {{event.name, t->count, t->times}};
  for (const Sink& sink : sized) {
    if (sink.name != event.name)
      continue;
    for (const int at : {sink.first, sink.second}) {
      if (at < 0 || static_cast<size_t>(at) >= event.args.size())
        continue;
      const ir::Node* expr = argumentOf(event, at);
      // A constant written in place (`(size_t)-1`) is meant as it is.
      if (!expr || declsOf(*expr).empty() || !settled(context, *expr))
        continue;
      // The number before it became unsigned.
      Value v = event.args[at];
      for (int depth = 0; v.isSym() && depth < 4; ++depth) {
        const engine::SymInfo& info = context.universe().sym(v.id);
        if (info.op.rfind("cast", 0) != 0 || info.args.size() != 1)
          break;
        v = info.args[0];
      }
      const auto type = context.intType(v);
      if (!type || !type->isSigned || type->isBool)
        continue;
      const Reach r = reachOf(context, v);
      // Input or rand() only: a constant -1 on a path is often one that the
      // values of globals rule out.
      const auto taint = context.taintOf(v);
      if (!taint || taint->has(Taint::kLow) || !r.lo || *r.lo >= 0)
        continue;
      engine::Context::Report report;
      report.defect = defect(type->width < 32 ? 194 : 195, "INT31-C");
      report.sink = event.node;
      report.cause = expr;
      report.eventKind = "sink";
      report.symbol = textOf(expr);
      report.value = r.str();
      report.decls = declsOf(*expr);
      const std::string what = "is converted to the unsigned size of " + event.name + "()";
      describeSource(report, *taint, "may be negative and " + what);
      context.report(std::move(report));
      return;
    }
    return;
  }
}

} // namespace kagami::checkers
