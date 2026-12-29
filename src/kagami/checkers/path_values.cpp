// src/kagami/checkers/path_values.cpp

#include "checkers/path_values.h"

#include <algorithm>

namespace kagami::checkers {

using K = ir::Node::Kind;

namespace {

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::Cast) &&
         !n->kids.empty())
    n = n->kids.back();
  return n;
}

} // namespace

std::vector<int> declsOf(const ir::Node& node) {
  std::vector<int> out;
  if ((node.kind == K::DeclRef || node.kind == K::Var) && node.declId >= 0)
    out.push_back(node.declId);
  for (const ir::Node* k : node.kids) {
    if (!k)
      continue;
    for (int d : declsOf(*k)) {
      if (std::find(out.begin(), out.end(), d) == out.end())
        out.push_back(d);
    }
  }
  return out;
}

bool settled(const engine::Context& context, const ir::Node& value) {
  return !context.incomplete() || declsOf(value).empty();
}

std::string textOf(const ir::Node* n) {
  n = unwrap(n);
  if (!n)
    return {};
  const auto kid = [&](size_t i) {
    return i < n->kids.size() ? textOf(n->kids[i]) : std::string();
  };
  switch (n->kind) {
  case K::Binary:
    return kid(0) + " " + n->opSpelling + " " + kid(1);
  case K::Unary: {
    const bool step = n->opSpelling == "++" || n->opSpelling == "--";
    const ir::Node* to = n->kids.empty() ? nullptr : n->kids.front();
    while (to && !to->kids.empty() && to->kids.front()->loc.offset < to->loc.offset)
      to = to->kids.front();
    return step && to && n->loc.offset >= to->loc.offset ? kid(0) + n->opSpelling
                                                         : n->opSpelling + kid(0);
  }
  case K::ArraySubscript:
    return kid(0) + "[" + kid(1) + "]";
  case K::MemberRef:
    return n->kids.empty() ? n->name : kid(0) + "." + n->name;
  default:
    return n->name.empty() ? n->stringValue : n->name;
  }
}

} // namespace kagami::checkers
