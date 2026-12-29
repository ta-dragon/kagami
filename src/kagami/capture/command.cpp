// src/kagami/capture/command.cpp — compiler command lines (T-82).

#include "capture/command.h"

#include "core/path.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace kagami::capture {

namespace {

constexpr int kMaxResponseDepth = 16;
constexpr size_t kMaxArgs = 100000;

std::string lower(std::string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/// Lower-case file name of a program without ".exe".
std::string programName(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string name = lower(slash == std::string::npos ? path : path.substr(slash + 1));
  if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
    name.resize(name.size() - 4);
  return name;
}

std::vector<std::string> splitWindows(const std::string& s, bool program) {
  std::vector<std::string> out;
  size_t i = 0;
  while (true) {
    while (i < s.size() && isSpace(s[i]))
      ++i;
    if (i >= s.size())
      return out;
    std::string arg;
    bool quoted = false;
    const bool first = program && out.empty();
    for (; i < s.size() && (quoted || !isSpace(s[i])); ++i) {
      if (first) { // the program name takes backslashes literally
        if (s[i] == '"')
          quoted = !quoted;
        else
          arg += s[i];
        continue;
      }
      size_t slashes = 0;
      while (i < s.size() && s[i] == '\\') {
        ++slashes;
        ++i;
      }
      if (i < s.size() && s[i] == '"') {
        arg.append(slashes / 2, '\\');
        if (slashes % 2) {
          arg += '"';
        } else if (quoted && i + 1 < s.size() && s[i + 1] == '"') {
          arg += '"';
          ++i;
        } else {
          quoted = !quoted;
        }
        continue;
      }
      arg.append(slashes, '\\');
      if (i >= s.size() || (!quoted && isSpace(s[i])))
        break;
      arg += s[i];
    }
    out.push_back(std::move(arg));
  }
}

std::vector<std::string> splitPosix(const std::string& s) {
  std::vector<std::string> out;
  std::string arg;
  bool started = false;
  char quote = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (quote == '\'') {
      if (c == '\'')
        quote = 0;
      else
        arg += c;
    } else if (c == '\\' && i + 1 < s.size()) {
      const char next = s[i + 1];
      if (next == '\n') {
        ++i; // line continuation
      } else if (quote == '"' && next != '"' && next != '\\' && next != '$' && next != '`') {
        arg += c;
      } else {
        arg += next;
        started = true;
        ++i;
      }
    } else if (quote == '"') {
      if (c == '"')
        quote = 0;
      else
        arg += c;
    } else if (c == '"' || c == '\'') {
      quote = c;
      started = true;
    } else if (isSpace(c)) {
      if (started || !arg.empty())
        out.push_back(std::move(arg));
      arg.clear();
      started = false;
    } else {
      arg += c;
    }
  }
  if (started || !arg.empty())
    out.push_back(std::move(arg));
  return out;
}

/// UTF-16 (after its BOM) to UTF-8.
std::string fromUtf16(const std::string& bytes, bool bigEndian) {
  std::u16string wide;
  for (size_t i = 2; i + 1 < bytes.size(); i += 2) {
    const auto a = static_cast<unsigned char>(bytes[i]);
    const auto b = static_cast<unsigned char>(bytes[i + 1]);
    wide += static_cast<char16_t>(bigEndian ? (a << 8) | b : (b << 8) | a);
  }
  try {
    return core::fromFsPath(std::filesystem::path(wide));
  } catch (const std::exception&) {
    return {};
  }
}

bool readText(const std::string& path, std::string& out) {
  std::error_code ec;
  const std::filesystem::path file = core::toFsPath(path);
  if (!std::filesystem::is_regular_file(file, ec))
    return false;
  std::ifstream in(file, std::ios::binary);
  if (!in)
    return false;
  out.assign(std::istreambuf_iterator<char>(in), {});
  if (out.rfind("\xFF\xFE", 0) == 0)
    out = fromUtf16(out, false);
  else if (out.rfind("\xFE\xFF", 0) == 0)
    out = fromUtf16(out, true);
  else if (out.rfind("\xEF\xBB\xBF", 0) == 0)
    out.erase(0, 3);
  return true;
}

bool expand(const std::vector<std::string>& in, const std::string& directory, Quoting quoting,
            int depth, std::vector<std::string>& out, std::string& error) {
  for (const std::string& arg : in) {
    if (out.size() > kMaxArgs) {
      error = "too many arguments";
      return false;
    }
    if (arg.size() < 2 || arg[0] != '@') {
      out.push_back(arg);
      continue;
    }
    const std::string path = core::absolutePath(arg.substr(1), directory);
    std::string text;
    if (depth >= kMaxResponseDepth) {
      error = "response files nest too deeply at " + path;
      return false;
    }
    if (!readText(path, text)) {
      error = "cannot read response file " + path;
      return false;
    }
    if (!expand(splitCommand(text, quoting, false), directory, quoting, depth + 1, out, error))
      return false;
  }
  return true;
}

/// Absolute form of a path argument ("=..." is sysroot-relative: kept).
std::string resolve(const std::string& value, const std::string& directory) {
  if (value.empty() || value[0] == '=' || directory.empty())
    return value;
  return core::absolutePath(value, directory);
}

/// A forced include is searched in the include path when not found here.
std::string resolveInclude(const std::string& value, const std::string& directory) {
  const std::string full = resolve(value, directory);
  std::error_code ec;
  return std::filesystem::exists(core::toFsPath(full), ec) ? full : value;
}

bool startsWith(const std::string& s, const std::string& prefix) { return s.rfind(prefix, 0) == 0; }

bool oneOf(const std::string& s, std::initializer_list<const char*> list) {
  return std::any_of(list.begin(), list.end(), [&](const char* item) { return s == item; });
}

bool anyPrefix(const std::string& s, std::initializer_list<const char*> list) {
  return std::any_of(list.begin(), list.end(),
                     [&](const char* item) { return startsWith(s, item); });
}

/// One GNU-style option that changes what the code means.
bool gnuSemantic(const std::string& a) {
  if (anyPrefix(a, {"-std=", "--std=", "--target=", "-march=", "-mtune=", "-mcpu=", "-mabi=",
                    "-mfpu=", "-mfloat-abi=", "-msse", "-mavx", "-mbmi",
                    "-stdlib=", "--sysroot=", "-fms-compatibility-version=", "-fmsc-version=",
                    "-fwchar-type=", "-fpack-struct=", "-fopenmp="}))
    return true;
  if (a.size() <= 3 && startsWith(a, "-O"))
    return true;
  if (oneOf(a, {"-Os", "-Og", "-Oz", "-Ofast", "-m32", "-m64", "-mthumb", "-marm", "-mfma",
                "-mpopcnt", "-maes", "-mlzcnt", "-ansi", "-trigraphs", "-nostdinc", "-nostdinc++",
                "-pthread", "-ffreestanding", "-fhosted"}))
    return true;
  if (!startsWith(a, "-f"))
    return false;
  return oneOf(a.substr(2), {"exceptions",
                             "no-exceptions",
                             "cxx-exceptions",
                             "rtti",
                             "no-rtti",
                             "signed-char",
                             "unsigned-char",
                             "no-signed-char",
                             "no-unsigned-char",
                             "short-enums",
                             "short-wchar",
                             "ms-extensions",
                             "ms-compatibility",
                             "delayed-template-parsing",
                             "char8_t",
                             "no-char8_t",
                             "coroutines",
                             "openmp",
                             "builtin",
                             "no-builtin",
                             "wrapv",
                             "trapv",
                             "pack-struct",
                             "sized-deallocation",
                             "aligned-new",
                             "declspec",
                             "gnu89-inline",
                             "operator-names",
                             "no-operator-names"});
}

/// Options that only concern code generation, output or warnings.
bool gnuIrrelevant(const std::string& a) {
  if (oneOf(a, {"-c",
                "-S",
                "-E",
                "-M",
                "-MM",
                "-MD",
                "-MMD",
                "-MP",
                "-MG",
                "-w",
                "-pipe",
                "-shared",
                "-static",
                "-rdynamic",
                "-v",
                "-pedantic",
                "-pedantic-errors",
                "-fPIC",
                "-fpic",
                "-fPIE",
                "-fpie",
                "-mwindows",
                "-mconsole",
                "-municode",
                "-fcolor-diagnostics",
                "-fno-color-diagnostics",
                "-fsyntax-only"}))
    return true;
  return anyPrefix(a, {"-g",
                       "-W",
                       "-l",
                       "-L",
                       "-fdiagnostics-",
                       "-fno-diagnostics-",
                       "-save-temps",
                       "-MF",
                       "-MT",
                       "-MQ",
                       "-ffunction-sections",
                       "-fdata-sections",
                       "-fomit-frame-pointer",
                       "-fno-omit-frame-pointer",
                       "-fstrict-aliasing",
                       "-fno-strict-aliasing",
                       "-fstack-protector",
                       "-fno-stack-protector",
                       "-fvisibility",
                       "-fcommon",
                       "-fno-common",
                       "-funroll",
                       "-finline",
                       "-fno-inline",
                       "-flto",
                       "-ffile-prefix-map=",
                       "-fdebug-prefix-map=",
                       "-fmacro-prefix-map="});
}

struct Translator {
  const std::vector<std::string>& in;
  const std::string& directory;
  FrontendCommand out;
  size_t i = 1;

  std::string next() { return i + 1 < in.size() ? in[++i] : std::string(); }

  void source(const std::string& path) { out.sources.push_back(path); }

  /// -I x / -Ix (and the other path options). True when `a` was consumed.
  bool pathOption(const std::string& a) {
    for (const char* name : {"-isystem", "-iquote", "-idirafter", "-iframework", "-isysroot",
                             "--sysroot", "-I", "-F"}) {
      const std::string option = name;
      if (!startsWith(a, option))
        continue;
      if (option == "--sysroot" && a.size() > option.size() && a[option.size()] != '=')
        continue;
      std::string value = a.substr(option.size());
      if (option == "--sysroot" && !value.empty())
        value.erase(0, 1);
      if (value.empty())
        value = next();
      if (!value.empty()) {
        out.args.push_back(option);
        out.args.push_back(resolve(value, directory));
      }
      return true;
    }
    return false;
  }

  void gnu(const std::string& a) {
    if (a.empty())
      return;
    if (a[0] != '-') {
      if (isSourcePath(a))
        source(a);
      return; // objects, libraries
    }
    if (a == "--") {
      while (i + 1 < in.size())
        gnu(in[++i]);
    } else if (a == "-o") {
      out.output = next();
    } else if (startsWith(a, "-o")) {
      out.output = a.substr(2);
    } else if (a == "-include-pch") {
      next(); // a precompiled header of another compiler cannot be read
    } else if (startsWith(a, "-include") || startsWith(a, "-imacros")) {
      const std::string option = a.substr(0, 8);
      const std::string value = a.size() > 8 ? a.substr(8) : next();
      out.args.push_back(option);
      out.args.push_back(resolveInclude(value, directory));
    } else if (pathOption(a)) {
    } else if (startsWith(a, "-D") || startsWith(a, "-U")) {
      const std::string value = a.size() > 2 ? a.substr(2) : next();
      out.args.push_back(a.substr(0, 2) + value);
    } else if (startsWith(a, "-x")) {
      const std::string value = a.size() > 2 ? a.substr(2) : next();
      out.cxx = startsWith(value, "c++");
      out.c = value == "c";
      out.args.push_back("-x");
      out.args.push_back(value);
    } else if (a == "-target") {
      out.args.push_back(a);
      out.args.push_back(next());
    } else if (startsWith(a, "-Wp,")) {
      wrapped(a.substr(4));
    } else if (a == "-Xpreprocessor") {
      const std::string inner = next();
      if (startsWith(inner, "-D") || startsWith(inner, "-U"))
        out.args.push_back(inner);
    } else if (a == "-Xclang") {
      xclang();
    } else if (oneOf(a, {"-MF", "-MT", "-MQ", "-Xlinker", "-Xassembler", "-arch", "-T", "-u", "-z",
                         "-l", "-L", "--serialize-diagnostics"})) {
      next();
    } else if (gnuSemantic(a)) {
      out.args.push_back(a);
      if (startsWith(a, "-std=") || startsWith(a, "--std="))
        out.standard = a.substr(a.find('=') + 1);
    } else if (!gnuIrrelevant(a)) {
      out.ignored.push_back(a);
    }
  }

  /// "-Wp,-DA,-UB": macros passed to the preprocessor.
  void wrapped(const std::string& list) {
    for (size_t start = 0; start < list.size();) {
      const size_t comma = std::min(list.find(',', start), list.size());
      const std::string item = list.substr(start, comma - start);
      if (item.size() > 2 && (startsWith(item, "-D") || startsWith(item, "-U")))
        out.args.push_back(item);
      start = comma + 1;
    }
  }

  /// "-Xclang X": only forced includes matter (CMake precompiled headers).
  void xclang() {
    const std::string inner = next();
    if (inner != "-include" && inner != "-include-pch")
      return;
    if (i + 1 < in.size() && in[i + 1] == "-Xclang")
      ++i;
    const std::string value = next();
    if (inner == "-include") {
      out.args.push_back("-include");
      out.args.push_back(resolveInclude(value, directory));
    }
  }

  bool isClOption(const std::string& a) const {
    if (a.size() < 2 || (a[0] != '-' && a[0] != '/'))
      return false;
    // "/home/x.c" is an input on a POSIX system.
    std::error_code ec;
    return !(a[0] == '/' && isSourcePath(a) && std::filesystem::exists(core::toFsPath(a), ec));
  }

  void cl(const std::string& a) {
    if (a.empty())
      return;
    if (!isClOption(a)) {
      if (isSourcePath(a))
        source(a);
      return;
    }
    if (a == "--") {
      while (i + 1 < in.size()) {
        if (isSourcePath(in[++i]))
          source(in[i]);
      }
      return;
    }
    const std::string o = a.substr(1); // name without '/' or '-'
    const auto value = [&](size_t n) { return o.size() > n ? o.substr(n) : next(); };
    if (o == "link") {
      i = in.size();
    } else if (o == "Xclang") {
      xclang();
    } else if (startsWith(o, "external:I")) {
      include("/imsvc", value(10));
    } else if (startsWith(o, "external:")) {
    } else if (startsWith(o, "imsvc")) {
      include("/imsvc", value(5));
    } else if (startsWith(o, "isystem") || startsWith(o, "-isystem")) {
      include("/imsvc", value(o[0] == '-' ? 8 : 7));
    } else if (startsWith(o, "I")) {
      include("/I", value(1));
    } else if (startsWith(o, "FI")) {
      out.args.push_back("/FI" + resolveInclude(value(2), directory));
    } else if (startsWith(o, "D") || startsWith(o, "U")) {
      std::string macro = value(1);
      const size_t hash = macro.find('#'); // cl: NAME#value
      if (hash != std::string::npos && macro.find('=') == std::string::npos)
        macro[hash] = '=';
      out.args.push_back("/" + o.substr(0, 1) + macro);
    } else if (startsWith(o, "std:")) {
      out.standard = o.substr(4);
      out.args.push_back("/" + o);
    } else if (o == "TP" || o == "TC") {
      out.cxx = o == "TP";
      out.c = o == "TC";
      out.args.push_back("/" + o);
    } else if (startsWith(o, "Tp") || startsWith(o, "Tc")) {
      out.cxx = o[1] == 'p';
      out.c = o[1] == 'c';
      out.args.push_back(out.cxx ? "/TP" : "/TC");
      source(value(2));
    } else if (startsWith(o, "Fo")) {
      out.output = o.size() > 2 ? o.substr(o[2] == ':' ? 3 : 2) : std::string();
      if (o == "Fo:")
        out.output = next();
    } else if (o == "o") {
      out.output = next();
    } else if (o == "Fe:" || o == "Fd:" || o == "Fa:" || o == "Fp:" || o == "Fi:") {
      next();
    } else if (startsWith(o, "clang:")) {
      out.args.push_back(a);
    } else if (anyPrefix(o, {"Zc:", "EH", "arch:", "Zp", "vd", "vm",
                             "fms-compatibility-version=", "-target=", "openmp"}) ||
               oneOf(o,
                     {"utf-8",       "J",  "X",  "MD", "MDd", "MT", "MTd", "LD", "LDd", "GR", "GR-",
                      "permissive-", "Za", "Ze", "Gd", "Gr",  "Gv", "Gz",  "Zl", "m32", "m64"})) {
      out.args.push_back((o[0] == '-' || o[0] == 'm') ? a : "/" + o);
    } else if (!anyPrefix(o, {"c",
                              "Fd",
                              "Fe",
                              "Fa",
                              "Fp",
                              "FR",
                              "Fr",
                              "Fm",
                              "Fi",
                              "W",
                              "w",
                              "O",
                              "Yc",
                              "Yu",
                              "diagnostics:",
                              "errorReport:",
                              "fp:",
                              "analyze",
                              "RTC",
                              "Qspectre",
                              "guard:",
                              "G",
                              "source-charset:",
                              "execution-charset:",
                              "validate-charset"}) &&
               !oneOf(o, {"nologo", "showIncludes", "Z7", "Zi", "ZI", "FS", "FC", "MP", "sdl",
                          "bigobj", "hotpatch", "Brepro", "permissive", "?"})) {
      out.ignored.push_back(a);
    }
  }

  void include(const char* option, const std::string& value) {
    if (!value.empty())
      out.args.push_back(option + resolve(value, directory));
  }
};

} // namespace

std::vector<std::string> splitCommand(const std::string& command, Quoting quoting, bool program) {
  return quoting == Quoting::Windows ? splitWindows(command, program) : splitPosix(command);
}

Quoting quotingFor(const std::string& command, const std::string& directory) {
  const bool drive = directory.size() > 1 && directory[1] == ':';
  if (drive || directory.rfind("\\\\", 0) == 0)
    return Quoting::Windows;
  const std::vector<std::string> head = splitWindows(command, true);
  if (!head.empty()) {
    const std::string program = lower(head.front());
    const std::string name = programName(program);
    if (name == "cl" || name == "clang-cl" ||
        (program.size() > 4 && program.compare(program.size() - 4, 4, ".exe") == 0))
      return Quoting::Windows;
  }
  return Quoting::Posix;
}

std::string quoteWindows(const std::string& arg) {
  if (!arg.empty() && arg.find_first_of(" \t\r\n\"") == std::string::npos)
    return arg;
  std::string out = "\"";
  size_t slashes = 0;
  for (const char c : arg) {
    if (c == '\\') {
      ++slashes;
      continue;
    }
    out.append(c == '"' ? slashes * 2 + 1 : slashes, '\\');
    slashes = 0;
    out += c;
  }
  out.append(slashes * 2, '\\');
  return out + "\"";
}

std::string joinCommand(const std::vector<std::string>& args) {
  std::string out;
  for (const std::string& arg : args)
    out += (out.empty() ? "" : " ") + quoteWindows(arg);
  return out;
}

bool expandResponseFiles(std::vector<std::string>& args, const std::string& directory,
                         Quoting quoting, std::string& error) {
  std::vector<std::string> out;
  if (!expand(args, directory, quoting, 0, out, error))
    return false;
  args = std::move(out);
  return true;
}

bool isClCommand(const std::vector<std::string>& args) {
  if (args.empty())
    return false;
  for (const std::string& arg : args) {
    if (arg.rfind("--driver-mode=", 0) == 0)
      return arg == "--driver-mode=cl";
  }
  const std::string name = programName(args.front());
  return name == "cl" || name.find("clang-cl") != std::string::npos;
}

bool isSourcePath(const std::string& path) {
  const size_t dot = path.find_last_of("./\\");
  if (dot == std::string::npos || path[dot] != '.')
    return false;
  return oneOf(lower(path.substr(dot)), {".c", ".cc", ".cpp", ".cxx", ".c++", ".i", ".ii"});
}

FrontendCommand toFrontend(const std::vector<std::string>& args, const std::string& directory) {
  Translator t{args, directory, {}};
  if (args.empty())
    return t.out;
  const bool clMode = isClCommand(args);
  const std::string name = programName(args.front());
  if (clMode) {
    t.out.args.push_back("--driver-mode=cl");
    // .../bin/Host*/<arch>/cl.exe names the target.
    const std::string program = lower(core::normalizePath(args.front()));
    if (program.find("/x86/cl") != std::string::npos)
      t.out.args.push_back("--target=i686-pc-windows-msvc");
    else if (program.find("/arm64/cl") != std::string::npos)
      t.out.args.push_back("--target=aarch64-pc-windows-msvc");
  } else if (name.find("++") != std::string::npos) {
    t.out.args.push_back("--driver-mode=g++");
    t.out.cxx = true;
  }
  for (; t.i < args.size(); ++t.i) {
    if (clMode)
      t.cl(args[t.i]);
    else
      t.gnu(args[t.i]);
  }
  return t.out;
}

} // namespace kagami::capture
