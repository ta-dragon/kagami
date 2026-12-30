// src/kagami/checkers/api_dangerous.cpp — functions that cannot be used safely
// (242, 377, 247, 558), permissions that are too wide (732, 560, 272, 284) and
// signal handlers that call what is not async-signal-safe (479, 364).

#include "checkers/api_checkers.h"
#include "checkers/ast_checker.h"

#include <map>

namespace kagami::checkers {

namespace {

using namespace ast;
using analysis::Impact;

// --- dangerous functions ---------------------------------------------------

bool isLibraryCall(const UnitFacts& unit, const Node& call) {
  // A function of the same name that this project defines is not the one.
  const Node* callee = strip(call.kids.empty() ? nullptr : call.kids.front());
  if (!callee || callee->declId < 0)
    return true;
  const auto it = unit.decls.find(callee->declId);
  if (it == unit.decls.end() || it->second->isSystemHeader)
    return true;
  for (const Node* k : it->second->kids) {
    if (k && k->kind == Kind::Compound)
      return false;
  }
  return true;
}

/// The function opens with O_EXCL: a file that someone else made first is noticed.
bool opensExclusively(const FunctionFacts& f) {
  for (const Node* call : f.calls) {
    if (!isCallTo(call, {"open", "open64", "_open", "_wopen"}))
      continue;
    if (anyOf(arg(*call, 1), [](const Node& n) {
          if (n.kind == Kind::DeclRef)
            return n.name == "O_EXCL" || n.name == "_O_EXCL";
          return n.kind == Kind::IntegerLiteral &&
                 (n.stringValue == "0200" || n.stringValue == "0x0400" ||
                  n.stringValue == "0x400" || n.stringValue == "0x0800");
        }))
      return true;
  }
  return false;
}

void dangerousCalls(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    if (name.empty() || !isLibraryCall(unit, *call))
      continue;
    if (name == "gets" && argCount(*call) == 1) {
      sink.report(
          f, *call,
          {{242}, 4, Impact::High, "'gets' writes past the buffer for a long line; use fgets"});
    } else if ((name == "tmpnam" || name == "tempnam" || name == "mktemp" || name == "_mktemp" ||
                name == "_tempnam" || name == "tmpnam_r" || name == "_wtmpnam" ||
                name == "_wtempnam" || name == "_wmktemp") &&
               !opensExclusively(f)) {
      sink.report(f, *call,
                  {{377},
                   3,
                   Impact::Medium,
                   "'" + name +
                       "' only makes a name: another process can create the file first; "
                       "use mkstemp"});
    } else if (name == "getlogin" || name == "cuserid") {
      sink.report(f, *call,
                  {{558},
                   2,
                   Impact::Low,
                   "'" + name +
                       "' names the owner of the terminal, which the user can change; "
                       "use getuid to identify the caller"});
    }
  }
  // A host name from a reverse lookup compared to decide something.
  for (const Node* call : f.calls) {
    if (!isCallTo(call, {"strcmp", "strncmp", "strcasecmp", "stricmp", "_stricmp", "wcscmp"}))
      continue;
    for (const size_t i : {size_t{0}, size_t{1}}) {
      const Node* a = strip(arg(*call, i));
      if (a && a->kind == Kind::MemberRef && a->name == "h_name") {
        sink.report(f, *call,
                    {{247, 350},
                     3,
                     Impact::Medium,
                     "a host name from DNS decides here; whoever controls the zone chooses it"});
      }
    }
  }
}

// --- permissions -----------------------------------------------------------

std::string octal(long long v) {
  std::string out;
  do {
    out.insert(out.begin(), static_cast<char>('0' + (v & 7)));
    v >>= 3;
  } while (v != 0);
  return "0" + out;
}

/// O_CREAT differs between systems; take the one of the unit's headers.
bool asksToCreate(const Node* flags) {
  // Written flags: an enumerator or a macro literal. glibc and MSVC spell
  // O_CREAT as 0100 and 0x0100.
  return anyOf(flags, [](const Node& n) {
    if (n.kind == Kind::DeclRef && n.name == "O_CREAT")
      return true;
    return n.kind == Kind::IntegerLiteral &&
           (n.stringValue == "0100" || n.stringValue == "0x0100" || n.stringValue == "0x40" ||
            n.stringValue == "0x0200");
  });
}

void permissions(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  for (const Node* call : f.calls) {
    const std::string name = calleeName(*call);
    const size_t n = argCount(*call);
    size_t modeAt = 0;
    if ((name == "open" || name == "open64") && n >= 2) {
      if (!asksToCreate(arg(*call, 1)))
        continue;
      if (n == 2) {
        sink.report(f, *call,
                    {{732},
                     4,
                     Impact::High,
                     "open with O_CREAT and no mode: the new file gets whatever is on the stack"});
        continue;
      }
      modeAt = 2;
    } else if (name == "openat" && n >= 3 && asksToCreate(arg(*call, 2))) {
      if (n == 3) {
        sink.report(f, *call, {{732}, 4, Impact::High, "openat with O_CREAT and no mode argument"});
        continue;
      }
      modeAt = 3;
    } else if ((name == "creat" || name == "chmod" || name == "fchmod") && n == 2) {
      modeAt = 1;
    } else if (name == "umask" && n == 1) {
      const auto mask = constant(unit, arg(*call, 0));
      if (mask && (*mask & 0022) == 0)
        sink.report(f, *call,
                    {{560, 732},
                     *mask == 0 ? 3 : 2,
                     Impact::Low,
                     "umask(" + octal(*mask) + ") lets every user write the files created later"});
      continue;
    } else {
      continue;
    }
    const auto mode = constant(unit, arg(*call, modeAt));
    if (!mode || (*mode & 0002) == 0)
      continue;
    // open/creat are cut by the umask, and 0666 is the usual way to leave the
    // choice to it; chmod is not.
    const bool masked = name != "chmod" && name != "fchmod";
    if (masked && (*mode & 0111) == 0)
      continue;
    sink.report(f, *call,
                {{732},
                 3,
                 Impact::Medium,
                 "mode " + octal(*mode) + " of '" + name + "' lets every user write the file"});
  }
}

/// Win32 calls that ask for every right on the object.
void win32Access(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  static const std::map<std::string, size_t> table = {
      {"CreateFileA", 1},      {"CreateFileW", 1},          {"CreateDesktopA", 4},
      {"CreateDesktopW", 4},   {"CreateWindowStationA", 2}, {"CreateWindowStationW", 2},
      {"RegCreateKeyExA", 5},  {"RegCreateKeyExW", 5},      {"RegOpenKeyExA", 3},
      {"RegOpenKeyExW", 3},    {"SHRegCreateUSKeyA", 1},    {"SHRegCreateUSKeyW", 1},
      {"SHRegOpenUSKeyA", 1},  {"SHRegOpenUSKeyW", 1},      {"OpenProcess", 0},
      {"OpenThread", 0},       {"OpenSCManagerA", 2},       {"OpenSCManagerW", 2},
      {"CreateNamedPipeA", 1}, {"CreateNamedPipeW", 1}};
  for (const Node* call : f.calls) {
    const auto it = table.find(calleeName(*call));
    if (it == table.end())
      continue;
    const auto access = constant(unit, arg(*call, it->second));
    if (!access)
      continue;
    const long long v = *access & 0xffffffffLL;
    const bool registry = it->first.rfind("Reg", 0) == 0 || it->first.rfind("SHReg", 0) == 0;
    const bool all = v == 0x10000000LL || (registry && v == 0xF003FLL) ||
                     (it->first == "OpenProcess" && v >= 0x1F0FFFLL && (v & 0xFFFF) != 0) ||
                     (it->first.rfind("OpenSCManager", 0) == 0 && v == 0xF003FLL);
    if (!all)
      continue;
    sink.report(
        f, *call,
        {{284, 272, 732},
         3,
         Impact::Low,
         "'" + it->first + "' asks for every right on the object; ask only for what is used"});
  }
}

void permissionsAll(const UnitFacts& unit, const FunctionFacts& f, Sink& sink) {
  permissions(unit, f, sink);
  win32Access(unit, f, sink);
}

// --- signal handlers -------------------------------------------------------

bool isAsyncUnsafe(const std::string& name) {
  static const std::set<std::string> unsafe = {
      "malloc",     "calloc",  "realloc",   "free",    "printf",
      "fprintf",    "sprintf", "snprintf",  "vprintf", "puts",
      "fputs",      "fputc",   "putchar",   "fwrite",  "fflush",
      "fopen",      "fclose",  "syslog",    "exit",    "longjmp",
      "siglongjmp", "strdup",  "localtime", "gmtime",  "pthread_mutex_lock"};
  return unsafe.count(name) != 0;
}

/// Functions installed with signal(), sigset() or `sa_handler =`.
std::set<const Node*> handlers(const UnitFacts& unit) {
  std::set<const Node*> out;
  const auto add = [&](const Node* value) {
    value = stripCasts(value);
    if (value && value->kind == Kind::Unary && value->opSpelling == "&" && !value->kids.empty())
      value = strip(value->kids[0]);
    if (!value || value->kind != Kind::DeclRef)
      return;
    const auto it = unit.decls.find(value->declId);
    if (it != unit.decls.end() && it->second->kind == Kind::Function)
      out.insert(it->second);
  };
  const auto visit = [&](const auto& self, const Node& n) -> void {
    if (n.kind == Kind::Call &&
        (calleeName(n) == "signal" || calleeName(n) == "bsd_signal" || calleeName(n) == "sigset") &&
        argCount(n) == 2)
      add(arg(n, 1));
    if (n.kind == Kind::Binary && n.opSpelling == "=" && n.kids.size() == 2) {
      const Node* lhs = strip(n.kids[0]);
      // sa_handler and sa_sigaction are macros over a union in glibc.
      if (lhs && lhs->kind == Kind::MemberRef &&
          (lhs->name == "sa_handler" || lhs->name == "sa_sigaction" ||
           lhs->name == "__sa_handler" || lhs->name == "__sa_sigaction"))
        add(n.kids[1]);
    }
    for (const Node* k : n.kids) {
      if (k)
        self(self, *k);
    }
  };
  for (const Node* fn : unit.functions)
    visit(visit, *fn);
  return out;
}

void signalHandlers(const UnitFacts& unit, Sink& sink) {
  std::set<const Node*> visited;
  std::vector<std::pair<const Node*, const Node*>> work; // function, handler
  const std::set<const Node*> roots = handlers(unit);
  // Declaration order keeps the output independent of pointer values.
  for (const Node* fn : unit.functions) {
    if (roots.count(fn))
      work.emplace_back(fn, fn);
  }
  for (size_t i = 0; i < work.size(); ++i) {
    const auto [fn, handler] = work[i];
    if (!visited.insert(fn).second)
      continue;
    const auto visit = [&, fn = fn, handler = handler](const auto& self, const Node& n) -> void {
      if (n.kind == Kind::Call) {
        const std::string name = calleeName(n);
        const Node* callee = strip(n.kids.empty() ? nullptr : n.kids.front());
        const auto it = callee ? unit.decls.find(callee->declId) : unit.decls.end();
        const bool defined = it != unit.decls.end() && it->second->kind == Kind::Function &&
                             !it->second->isSystemHeader && !it->second->kids.empty() &&
                             it->second->kids.back()->kind == Kind::Compound;
        if (defined) {
          work.emplace_back(it->second, handler);
        } else if (isAsyncUnsafe(name)) {
          std::vector<int> cwe = {479};
          if (name == "free")
            cwe.push_back(364);
          sink.report(fn->name, n.loc,
                      {cwe, 3, Impact::Medium,
                       "'" + name + "' is not async-signal-safe and runs in the signal handler '" +
                           handler->name + "'"});
        }
      }
      for (const Node* k : n.kids) {
        if (k)
          self(self, *k);
      }
    };
    visit(visit, *fn);
  }
}

} // namespace

bool addDangerousApiCheckers(analysis::CheckerRegistry& registry) {
  bool ok = addChecker(registry, "KGM-SEC-001", "DANGEROUS_FUNCTION", "security", 3, Impact::Medium,
                       dangerousCalls);
  ok = addChecker(registry, "KGM-SEC-002", "INSECURE_PERMISSIONS", "security", 3, Impact::Medium,
                  permissionsAll) &&
       ok;
  ok = addChecker(registry, "KGM-SEC-003", "SIGNAL_UNSAFE_HANDLER", "security", 3, Impact::Medium,
                  nullptr, signalHandlers) &&
       ok;
  return ok;
}

} // namespace kagami::checkers
