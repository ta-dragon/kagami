// src/kagami/checkers/off_by_one.cpp — KGM-BUF-003 implementation.

#include "checkers/off_by_one.h"

#include "checkers/buffer_access.h"
#include "checkers/path_values.h"

#include <algorithm>

namespace kagami::checkers {

OffByOneChecker::OffByOneChecker()
    : PathChecker("KGM-BUF-003", "OFF_BY_ONE", "buf", analysis::EngineKind::Symbolic, 3,
                  analysis::Impact::Medium) {}

namespace {

using K = ir::Node::Kind;

const ir::Node* bare(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::ExprStmt) &&
         n->kids.size() == 1)
    n = n->kids.front();
  return n;
}

bool isVariable(const ir::Node* n, int decl) {
  n = bare(n);
  return n && n->kind == K::DeclRef && n->declId == decl;
}

bool reads(const ir::Node& n, int decl) {
  const auto decls = declsOf(n);
  return std::find(decls.begin(), decls.end(), decl) != decls.end();
}

struct Array {
  std::string name;
  long long length = 0;
  bool chars = false;
};

/// What a loop body does with its variable.
struct Body {
  std::vector<Array> indexed; ///< arrays subscripted with exactly the variable
  bool subscripts = false;    ///< anything is subscripted at all
  bool next = false;          ///< `a[i + 1]`
  bool guarded = false;       ///< the variable is compared again
};

void scan(const ir::Node& n, int decl, Body& out) {
  if (n.kind == K::ArraySubscript && n.kids.size() == 2) {
    out.subscripts = true;
    const ir::Node* base = bare(n.kids[0]);
    const ir::Node* index = bare(n.kids[1]);
    // Not `T tail[1]` at the end of a record: it stands for a longer array.
    if (isVariable(index, decl) && base && base->type && base->type->arraySize &&
        !(base->kind == K::MemberRef && *base->type->arraySize <= 1)) {
      const ir::Type* element = base->type->elementType;
      out.indexed.push_back({textOf(base), static_cast<long long>(*base->type->arraySize),
                             element && element->sizeBytes == 1});
    } else if (index && index->kind == K::Binary && index->opSpelling == "+" &&
               reads(*index, decl)) {
      out.next = true;
    }
  }
  if (n.kind == K::Binary && reads(n, decl) &&
      (n.opSpelling == "<" || n.opSpelling == ">" || n.opSpelling == "<=" || n.opSpelling == ">=" ||
       n.opSpelling == "==" || n.opSpelling == "!="))
    out.guarded = true;
  for (const ir::Node* k : n.kids) {
    if (k)
      scan(*k, decl, out);
  }
}

void localArrays(const ir::Node& n, std::vector<Array>& out) {
  if (n.kind == K::Var && n.type && n.type->arraySize)
    out.push_back({n.name, static_cast<long long>(*n.type->arraySize), false});
  for (const ir::Node* k : n.kids) {
    if (k)
      localArrays(*k, out);
  }
}

/// `len - 1` of a named value; `MAX - 1` of two constants says what it means.
bool isMinusOne(const ir::Node* n) {
  n = bare(n);
  if (!n || n->kind != K::Binary || n->opSpelling != "-" || n->kids.size() != 2)
    return false;
  const ir::Node* of = bare(n->kids[0]);
  const ir::Node* one = bare(n->kids[1]);
  return of && (of->kind == K::DeclRef || of->kind == K::MemberRef) && one &&
         one->kind == K::IntegerLiteral && one->intValue == 1;
}

bool mentionsSizeof(const ir::Node& n) {
  if (n.kind == K::SizeOf)
    return true;
  for (const ir::Node* k : n.kids) {
    if (k && mentionsSizeof(*k))
      return true;
  }
  return false;
}

} // namespace

void OffByOneChecker::onOperator(engine::Context& context, const engine::OperatorEvent& event) {
  const ir::Node* n = event.node;
  if (!event.loop || !n || n->kind != K::Binary || n->kids.size() != 2 ||
      (n->opSpelling != "<" && n->opSpelling != "<="))
    return;
  const ir::Node* variable = bare(n->kids[0]);
  const ir::Node* limit = bare(n->kids[1]);
  if (!variable || variable->kind != K::DeclRef || variable->declId < 0 || !limit)
    return;
  const Bounds bound = boundsOf(context, event.rhs);
  if (!bound.exact())
    return;
  const bool strict = n->opSpelling == "<";
  const long long last = *bound.lo - (strict ? 1 : 0); // largest value in the body

  Body body;
  for (const ir::Node* k : event.loop->kids) {
    if (k && k != n && (k->kind == K::Compound || k == event.loop->kids.back()))
      scan(*k, variable->declId, body);
  }
  std::vector<Array> arrays = body.indexed;
  // The bound alone, as `sum += i`: only `i <= 8` written for an array of 8, not
  // whatever array happens to be about that long.
  if (!body.subscripts && !strict && limit->kind == K::IntegerLiteral)
    localArrays(context.function(), arrays);
  for (const Array& a : arrays) {
    const bool many = last == a.length && !body.guarded;
    // `i < len - 1` misses the last element, unless that is left on purpose:
    // the terminator of a string, or a look at `a[i + 1]`.
    const bool few = strict && last == a.length - 2 && isMinusOne(limit) && !body.next &&
                     !a.chars && !mentionsSizeof(*limit);
    if (!many && !few)
      continue;
    engine::Context::Report r;
    r.defect = defect(193);
    r.defect.notes.push_back("buffer '" + a.name + "' (length " + std::to_string(a.length) +
                             "): loop bound " + variable->name + " " + n->opSpelling + " " +
                             textOf(limit) + " reaches max index " + std::to_string(last) +
                             (many ? " — one iteration too many" : " — one iteration too few"));
    analysis::DefectEvent e;
    e.kind = "bound";
    e.symbol = variable->name;
    e.value = textOf(limit);
    e.loc.file = n->loc.file;
    e.loc.line = static_cast<int>(n->loc.line);
    e.loc.column = static_cast<int>(n->loc.col);
    r.before.push_back(std::move(e));
    r.sink = n;
    r.eventKind = "offbyone";
    r.symbol = a.name;
    r.value = many ? "too many" : "too few";
    context.report(std::move(r));
    return;
  }
}

void OffByOneChecker::onIndex(engine::Context& context, const engine::IndexEvent& event) {
  const auto f = bufferFinding(context, event);
  if (!f || f->kind != BufferFinding::Kind::Equal)
    return;
  engine::Context::Report r;
  r.defect = defect(193);
  r.defect.notes.push_back(f->detail);
  if (f->integrity)
    r.defect.integrity = f->integrity;
  r.sink = f->node;
  r.eventKind = "offbyone";
  r.symbol = f->buffer;
  r.value = "too many";
  r.decls = f->decls;
  context.report(std::move(r));
}

} // namespace kagami::checkers
