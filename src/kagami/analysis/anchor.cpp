// src/kagami/analysis/anchor.cpp — see anchor.h.

#include "analysis/anchor.h"

#include "ir/ir_dump.h"

#include <regex>

namespace kagami::analysis {

namespace {

bool isWrapper(const ir::Node& n) {
  return (n.kind == ir::Node::Kind::ParenExpr || n.kind == ir::Node::Kind::Unexposed) &&
         n.kids.size() == 1 && n.kids.front();
}

/// Position-free structural text of a subtree.
void renderExpr(const ir::Node& n, std::string& out) {
  if (isWrapper(n)) {
    renderExpr(*n.kids.front(), out);
    return;
  }
  out += '(';
  out += n.kindName();
  if (!n.name.empty())
    out += " " + withoutPositions(n.name);
  if (!n.opSpelling.empty())
    out += " " + n.opSpelling;
  // A literal is identified by its value, so `10` and a macro for it agree.
  if (n.intValue && !n.isLineNumber)
    out += " " + std::to_string(*n.intValue);
  if (n.floatValue)
    out += " " + std::to_string(*n.floatValue);
  if (!n.stringValue.empty() && !n.intValue && !n.floatValue)
    out += " " + std::to_string(n.stringValue.size()) + ":" + n.stringValue;
  if (n.kind == ir::Node::Kind::Cast && n.type)
    out += " " + withoutPositions(ir::typeToString(n.type));
  for (const ir::Node* k : n.kids) {
    if (k)
      renderExpr(*k, out);
  }
  out += ')';
}

/// The sink's own text: statements with bodies are reduced to their head.
std::string renderSink(const ir::Node& n) {
  using K = ir::Node::Kind;
  std::string out;
  switch (n.kind) {
  case K::Function:
  case K::Var: {
    const bool lambda = n.name.rfind("lambda@", 0) == 0; // the name holds its position
    return std::string("(") + n.kindName() + " " + (lambda ? "(lambda)" : n.name) + ")";
  }
  case K::Compound:
  case K::If:
  case K::While:
  case K::DoWhile:
  case K::For:
  case K::Switch:
    out = std::string("(") + n.kindName();
    if (!n.kids.empty() && n.kids.front())
      renderExpr(*n.kids.front(), out);
    return out + ")";
  default:
    renderExpr(n, out);
    return out;
  }
}

void collectNames(const ir::Node& n, std::set<std::string>& out) {
  if ((n.kind == ir::Node::Kind::DeclRef || n.kind == ir::Node::Kind::MemberRef ||
       n.kind == ir::Node::Kind::Var) &&
      !n.name.empty())
    out.insert(n.name);
  for (const ir::Node* k : n.kids) {
    if (k)
      collectNames(*k, out);
  }
}

std::set<std::string> targetNames(const ir::Node* target) {
  std::set<std::string> out;
  if (!target)
    return out;
  if (target->kind == ir::Node::Kind::Var)
    out.insert(target->name);
  else if (!target->kids.empty() && target->kids.front())
    collectNames(*target->kids.front(), out);
  return out;
}

} // namespace

std::string withoutPositions(const std::string& s) {
  static const std::regex pattern(
      R"(\((unnamed|anonymous|lambda)( [a-z]+)? at .*?:[0-9]+:[0-9]+\))");
  return s.find(" at ") == std::string::npos ? s : std::regex_replace(s, pattern, "($1)");
}

std::string sinkAnchorOf(const ir::Node& sink, const ir::Node* target) {
  std::string out = renderSink(sink) + "->";
  for (const std::string& t : targetNames(target))
    out += t + ",";
  return out;
}

std::set<std::string> sinkSymbols(const ir::Node& sink, const ir::Node* target) {
  std::set<std::string> names = targetNames(target);
  collectNames(sink, names);
  return names;
}

} // namespace kagami::analysis
