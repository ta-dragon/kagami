#include "ir/ir_dump.h"

#include <cstdio>
#include <sstream>

namespace kagami::ir {

namespace {

std::string basenameOf(const std::string& path) {
  auto pos = path.find_last_of("/\\");
  return pos == std::string::npos ? path : path.substr(pos + 1);
}

std::string shortLoc(const SourceLocation& loc) {
  if (!loc.valid())
    return {};
  return basenameOf(loc.file) + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.col);
}

// ---------------------------------------------------------------------------
// Text dump
// ---------------------------------------------------------------------------

std::string functionSignature(const Node& fn) {
  // Function name(params) -> retType
  std::string out = fn.name + "(";
  bool first = true;
  for (const Node* k : fn.kids) {
    if (k->kind != Node::Kind::ParmVar)
      continue;
    if (!first)
      out += ", ";
    first = false;
    out += typeToString(k->type);
    out += ' ';
    out += k->name;
  }
  out += ")";
  if (fn.type && fn.type->returnType)
    out += " -> " + typeToString(fn.type->returnType);
  return out;
}

void dumpNode(const Node& n, int depth, std::string& out) {
  for (int i = 0; i < depth * 2; ++i)
    out += ' ';
  out += '#';
  out += std::to_string(n.id);
  out += ' ';

  if (n.kind == Node::Kind::Function) {
    out += n.kindName();
    out += ' ';
    out += functionSignature(n);
  } else {
    out += n.kindName();
    if (!n.name.empty()) {
      out += ' ';
      out += n.name;
    }
    if (!n.opSpelling.empty()) {
      out += " op=\"";
      out += n.opSpelling;
      out += '"';
    }
  }

  if (n.type && n.kind != Node::Kind::Function) {
    out += " : ";
    out += typeToString(n.type);
  }
  if (n.intValue)
    out += " = " + std::to_string(*n.intValue);
  if (n.floatValue)
    out += " = " + std::to_string(*n.floatValue);
  if (!n.stringValue.empty()) {
    out += " = \"";
    for (char c : n.stringValue) {
      if (c == '"' || c == '\\')
        out += '\\';
      out += c;
    }
    out += '"';
  }
  if (n.isImplicit)
    out += " (implicit)";
  if (n.refId >= 0) {
    out += " ->#";
    out += std::to_string(n.refId);
  }
  if (n.isArrayForm)
    out += " []";
  if (n.isPlacement)
    out += " (placement)";
  if (n.isUnevaluated)
    out += " (unevaluated)";
  if (n.loc.valid()) {
    out += "  @" + shortLoc(n.loc);
  }
  out += '\n';

  for (const std::vector<Node*>* list :
       {&n.kids, &n.unevaluatedKids, &n.refCaptures, &n.localMethods}) {
    for (const Node* k : *list) {
      if (k)
        dumpNode(*k, depth + 1, out);
    }
  }
  if (n.lambdaFn)
    dumpNode(*n.lambdaFn, depth + 1, out);
}

// ---------------------------------------------------------------------------
// JSON dump
// ---------------------------------------------------------------------------

void jsonEscape(const std::string& s, std::string& out) {
  out += '"';
  for (char c : s) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(c));
        out += buf;
      } else {
        out += c;
      }
    }
  }
  out += '"';
}

void nodeJson(const Node& n, std::string& out) {
  out += '{';
  out += "\"id\":";
  out += std::to_string(n.id);
  out += ",\"kind\":";
  jsonEscape(n.kindName(), out);
  if (!n.name.empty()) {
    out += ",\"name\":";
    jsonEscape(n.name, out);
  }
  if (!n.opSpelling.empty()) {
    out += ",\"op\":";
    jsonEscape(n.opSpelling, out);
  }
  if (n.type) {
    out += ",\"type\":";
    jsonEscape(typeToString(n.type), out);
  }
  if (n.intValue) {
    out += ",\"intValue\":";
    out += std::to_string(*n.intValue);
  }
  if (n.floatValue) {
    out += ",\"floatValue\":";
    out += std::to_string(*n.floatValue);
  }
  if (!n.stringValue.empty()) {
    out += ",\"stringValue\":";
    jsonEscape(n.stringValue, out);
  }
  if (n.refId >= 0) {
    out += ",\"refId\":";
    out += std::to_string(n.refId);
  }
  if (n.isImplicit)
    out += ",\"implicit\":true";
  if (n.declId >= 0)
    out += ",\"declId\":" + std::to_string(n.declId);
  if (n.isUnevaluated)
    out += ",\"unevaluated\":true";
  if (n.isArrayForm)
    out += ",\"arrayForm\":true";
  if (n.isPlacement)
    out += ",\"placement\":true";
  if (n.loc.valid()) {
    out += ",\"loc\":{\"file\":";
    jsonEscape(n.loc.file, out);
    out += ",\"line\":";
    out += std::to_string(n.loc.line);
    out += ",\"col\":";
    out += std::to_string(n.loc.col);
    out += '}';
  }
  const auto list = [&out](const char* key, const std::vector<Node*>& nodes) {
    if (nodes.empty())
      return;
    out += ",\"";
    out += key;
    out += "\":[";
    bool first = true;
    for (const Node* k : nodes) {
      if (!k)
        continue;
      if (!first)
        out += ',';
      first = false;
      nodeJson(*k, out);
    }
    out += ']';
  };
  list("kids", n.kids);
  list("unevaluated", n.unevaluatedKids);
  list("refCaptures", n.refCaptures);
  list("localMethods", n.localMethods);
  if (n.lambdaFn) {
    out += ",\"lambdaFn\":";
    nodeJson(*n.lambdaFn, out);
  }
  out += '}';
}

} // namespace

std::string dumpText(const TranslationUnit& tu) {
  std::string out;
  out += "TU ";
  out += tu.file;
  out += " [";
  out += tu.lang;
  if (!tu.std.empty()) {
    out += ' ';
    out += tu.std;
  }
  out += "]\n";
  out += "  diagnostics: " + std::to_string(tu.diagnostics.size()) + "\n";
  out += "  nodes: " + std::to_string(tu.arena ? tu.arena->nodeCount() : 0) + "\n";
  out += "--- IR ---\n";
  if (tu.root)
    dumpNode(*tu.root, 0, out);
  return out;
}

std::string dumpJson(const TranslationUnit& tu) {
  std::string out;
  out += "{\"file\":";
  jsonEscape(tu.file, out);
  out += ",\"lang\":";
  jsonEscape(tu.lang, out);
  out += ",\"std\":";
  jsonEscape(tu.std, out);
  out += ",\"diagnostics\":[";
  for (size_t i = 0; i < tu.diagnostics.size(); ++i) {
    const Diagnostic& d = tu.diagnostics[i];
    if (i)
      out += ',';
    out += "{\"severity\":";
    switch (d.severity) {
    case Diagnostic::Severity::Ignored:
      out += "\"ignored\"";
      break;
    case Diagnostic::Severity::Note:
      out += "\"note\"";
      break;
    case Diagnostic::Severity::Warning:
      out += "\"warning\"";
      break;
    case Diagnostic::Severity::Error:
      out += "\"error\"";
      break;
    case Diagnostic::Severity::Fatal:
      out += "\"fatal\"";
      break;
    }
    out += ",\"message\":";
    jsonEscape(d.message, out);
    if (d.loc.valid()) {
      out += ",\"line\":";
      out += std::to_string(d.loc.line);
    }
    out += '}';
  }
  out += "],\"root\":";
  if (tu.root) {
    nodeJson(*tu.root, out);
  } else {
    out += "null";
  }
  out += "}\n";
  return out;
}

} // namespace kagami::ir