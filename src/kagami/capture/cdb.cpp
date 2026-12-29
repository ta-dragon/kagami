// src/kagami/capture/cdb.cpp — Capture.CDB (T-45, T-82).

#include "capture/cdb.h"

#include "core/json_reader.h"
#include "core/path.h"

#include <fstream>
#include <iterator>

namespace kagami::capture {

namespace {

bool readEntry(const core::Json& value, const std::string& base, CompileEntry& entry,
               std::string& command, std::string& error) {
  if (value.type != core::Json::Type::Object) {
    error = "not an object";
    return false;
  }
  const auto text = [&](const char* key, std::string& out) {
    const core::Json* member = value.find(key);
    if (!member)
      return true;
    if (!member->isString()) {
      error = std::string("\"") + key + "\" is not a string";
      return false;
    }
    out = member->text;
    return true;
  };
  std::string directory;
  if (!text("directory", directory) || !text("file", entry.file) || !text("output", entry.output) ||
      !text("command", command))
    return false;
  if (entry.file.empty()) {
    error = "\"file\" is missing";
    return false;
  }
  entry.directory = directory.empty() ? base : core::absolutePath(directory, base);
  if (const core::Json* arguments = value.find("arguments")) {
    if (arguments->type != core::Json::Type::Array) {
      error = "\"arguments\" is not an array";
      return false;
    }
    command.clear();
    for (const core::Json& item : arguments->items) {
      if (!item.isString()) {
        error = "\"arguments\" holds a non-string";
        return false;
      }
      entry.arguments.push_back(item.text);
      command += (command.empty() ? "" : " ") + item.text;
    }
    entry.quoting = quotingFor(joinCommand(entry.arguments), directory);
  } else {
    entry.quoting = quotingFor(command, directory);
    entry.arguments = splitCommand(command, entry.quoting);
  }
  if (entry.arguments.empty()) {
    error = "no \"arguments\" or \"command\"";
    return false;
  }
  return true;
}

} // namespace

CompileDB loadCompileDB(const std::string& path) {
  CompileDB db;
  std::ifstream in(core::toFsPath(path), std::ios::binary);
  if (!in) {
    db.error = "cannot open " + path;
    return db;
  }
  const std::string content{std::istreambuf_iterator<char>(in), {}};
  core::Json root;
  std::string error;
  if (!core::parseJson(content, root, error)) {
    db.error = path + ": " + error;
    return db;
  }
  if (root.type != core::Json::Type::Array) {
    db.error = path + ": the top-level value is not an array";
    return db;
  }
  const std::string base = core::fromFsPath(core::toFsPath(core::absolutePath(path)).parent_path());
  for (size_t i = 0; i < root.items.size(); ++i) {
    CompileEntry entry;
    std::string command;
    if (!readEntry(root.items[i], base, entry, command, error)) {
      db.error = path + ": entry " + std::to_string(i + 1) + ": " + error;
      db.entries.clear();
      db.tuToCommand.clear();
      return db;
    }
    db.tuToCommand[entry.file] = command;
    db.entries.push_back(std::move(entry));
  }
  if (db.entries.empty())
    db.error = "no TU entries";
  return db;
}

std::string lookupCommand(const CompileDB& db, const std::string& file) {
  auto it = db.tuToCommand.find(file);
  return it == db.tuToCommand.end() ? std::string() : it->second;
}

} // namespace kagami::capture
