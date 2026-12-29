// src/kagami/capture/command.h — compiler command lines (T-82, R22).
//
// Arguments stay arrays. A command *string* is split once, by the rules of the
// system that wrote it: Windows (CommandLineToArgvW / MSVC CRT) when the
// working directory is a drive or UNC path or the compiler is cl, clang-cl or
// an .exe; POSIX shell quoting otherwise. The same rules apply to the response
// files of that command.

#pragma once

#include <string>
#include <vector>

namespace kagami::capture {

enum class Quoting { Windows, Posix };

/// program: the first token is the program name (no backslash escapes).
std::vector<std::string> splitCommand(const std::string& command, Quoting quoting,
                                      bool program = true);

/// The rule for a command string written in `directory`.
Quoting quotingFor(const std::string& command, const std::string& directory);

/// The inverse of splitCommand(Windows) for one argument.
std::string quoteWindows(const std::string& arg);

/// One display string that splitCommand(.., Windows) splits back into args.
std::string joinCommand(const std::vector<std::string>& args);

/// Replace every @file (relative to directory; UTF-8 or UTF-16 with BOM;
/// nested) by its arguments. A file that cannot be read is an error.
bool expandResponseFiles(std::vector<std::string>& args, const std::string& directory,
                         Quoting quoting, std::string& error);

/// True for cl / clang-cl (also with --driver-mode=cl).
bool isClCommand(const std::vector<std::string>& args);

/// What the frontend needs from one compiler command.
struct FrontendCommand {
  std::vector<std::string> args;    ///< clang arguments, without the source file
  std::vector<std::string> sources; ///< C/C++ inputs, as written
  std::vector<std::string> ignored; ///< unknown options that were left out
  std::string output;               ///< -o / /Fo value, "" if none
  std::string standard;             ///< -std= / /std: value, "" if none
  bool cxx = false;                 ///< compiled as C++ regardless of extension
  bool c = false;                   ///< compiled as C regardless of extension
};

/// args[0] is the compiler. Relative include paths are resolved against
/// directory. Unknown options are listed in `ignored`, never passed on.
FrontendCommand toFrontend(const std::vector<std::string>& args, const std::string& directory);

/// .c .cc .cpp .cxx .c++, or preprocessed .i .ii (any case).
bool isSourcePath(const std::string& path);

} // namespace kagami::capture
