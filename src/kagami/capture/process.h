// src/kagami/capture/process.h — the platform part of build capture (T-82).
//
// Processes are started from argument arrays with their own environment; the
// parent's environment is never modified.

#pragma once

#include <map>
#include <string>
#include <vector>

namespace kagami::capture {

/// Variables set in a child on top of the parent's environment.
using Environment = std::map<std::string, std::string>;

std::string getEnvironment(const std::string& name);
std::vector<std::string> splitPathList(const std::string& list);
std::string joinPathList(const std::vector<std::string>& directories);

/// Full path of `name` in `directories` (on Windows also name.exe/.cmd/.bat),
/// skipping the directories in `skip`; "" when not found.
std::string findProgram(const std::string& name, const std::vector<std::string>& directories,
                        const std::vector<std::string>& skip = {});

std::string executablePath();
unsigned long processId();

/// Run args (args[0] looked up in the child's PATH) and wait. A batch file
/// runs through cmd.exe with every argument quoted; arguments cmd.exe cannot
/// take literally are refused. -1 with `error` when nothing ran.
int runProgram(const std::vector<std::string>& args, const Environment& env, std::string& error);

/// Run a command line of the platform shell (the caller's own command).
int runShell(const std::string& command, const Environment& env, std::string& error);

/// Run program with this process's own argument list, unchanged.
int forwardToProgram(const std::string& program, const std::vector<std::string>& args,
                     std::string& error);

/// Append one line in a single write, safe between processes.
bool appendLine(const std::string& path, const std::string& line);

} // namespace kagami::capture
