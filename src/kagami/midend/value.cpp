// src/kagami/midend/value.cpp — expression → Value extraction.
//
// Spec trace: 02-architecture §3.2; impl 0003 T-06.

#include "midend/value.h"

#include "ir/ir_dump.h" // typeToString
#include "midend/int_type.h"

namespace kagami::midend {

std::string kindName(Value::Kind k) {
  switch (k) {
  case Value::Kind::Literal:
    return "literal";
  case Value::Kind::Symbol:
    return "symbol";
  case Value::Kind::Op:
    return "op";
  case Value::Kind::Index:
    return "index";
  case Value::Kind::Member:
    return "member";
  case Value::Kind::Cast:
    return "cast";
  case Value::Kind::Call:
    return "call";
  case Value::Kind::Unknown:
    break;
  }
  return "unknown";
}
namespace {

const ir::Node* unwrapParen(const ir::Node* n) {
  while (n && (n->kind == ir::Node::Kind::ParenExpr || n->kind == ir::Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

Value extractOperand(const ir::Node* n) {
  const ir::Node* u = unwrapParen(n);
  return u ? extractValue(*u) : Value{};
}

} // namespace

Value extractValue(const ir::Node& e) {
  // LLVM 23 libclang quirk (ADR 0001): some expression positions expose a
  // CXCursor_UnexposedExpr wrapper (e.g. return operands, binary operands).
  // A single-child wrapper is transparent — descend into it.
  if (e.kind == ir::Node::Kind::Unexposed) {
    if (e.kids.size() == 1 && e.kids.front())
      return extractValue(*e.kids.front());
    // 0 or 2+ kids: no unambiguous inner expression → Unknown below.
  }

  Value v;
  v.type = e.type;
  switch (e.kind) {
  case ir::Node::Kind::IntegerLiteral: {
    v.kind = Value::Kind::Literal;
    // An unreadable (macro-expanded) literal stays symbolic.
    const auto value = literalValue(e);
    v.text = e.isLineNumber ? "__LINE__" : value ? std::to_string(*value) : e.stringValue;
    break;
  }
  case ir::Node::Kind::NullLiteral:
    v.kind = Value::Kind::Literal;
    v.text = "0";
    break;
  case ir::Node::Kind::FloatingLiteral:
    v.kind = Value::Kind::Literal;
    if (e.floatValue)
      v.text = std::to_string(*e.floatValue);
    break;
  case ir::Node::Kind::BoolLiteral:
    v.kind = Value::Kind::Literal;
    v.text = e.intValue && *e.intValue ? "true" : "false";
    break;
  case ir::Node::Kind::CharacterLiteral:
  case ir::Node::Kind::StringLiteral:
    v.kind = Value::Kind::Literal;
    v.text = e.stringValue;
    break;
  case ir::Node::Kind::DeclRef:
    v.kind = Value::Kind::Symbol;
    v.text = e.name;
    v.refTarget = e.refId;
    break;
  case ir::Node::Kind::Binary:
  case ir::Node::Kind::Unary:
    v.kind = Value::Kind::Op;
    v.text = e.opSpelling;
    for (ir::Node* k : e.kids)
      v.ops.push_back(extractOperand(k));
    break;
  case ir::Node::Kind::ArraySubscript:
    v.kind = Value::Kind::Index;
    for (ir::Node* k : e.kids)
      v.ops.push_back(extractOperand(k));
    break;
  case ir::Node::Kind::MemberRef:
    v.kind = Value::Kind::Member;
    v.text = e.name; // member name (frontend-resolved)
    if (!e.kids.empty())
      v.ops.push_back(extractOperand(e.kids.front()));
    break;
  case ir::Node::Kind::Cast:
    v.kind = Value::Kind::Cast;
    if (!e.kids.empty())
      v.ops.push_back(extractOperand(e.kids.front()));
    break;
  case ir::Node::Kind::Call: {
    v.kind = Value::Kind::Call;
    // Callee: first DeclRef child (unwrap transparent wrappers).
    for (ir::Node* k : e.kids) {
      const ir::Node* u = unwrapParen(k);
      if (u && u->kind == ir::Node::Kind::DeclRef) {
        v.text = u->name;
        break;
      }
    }
    bool seenCallee = false;
    for (ir::Node* k : e.kids) {
      const ir::Node* u = unwrapParen(k);
      if (!u)
        continue;
      if (!seenCallee && u->kind == ir::Node::Kind::DeclRef) {
        seenCallee = true;
        continue; // skip callee, args follow
      }
      v.ops.push_back(extractValue(*u));
    }
    break;
  }
  case ir::Node::Kind::ParenExpr:
    return extractOperand(&e); // transparent
  case ir::Node::Kind::ImplicitValueInit:
  case ir::Node::Kind::SizeOf:
  case ir::Node::Kind::Construct:
  case ir::Node::Kind::InitList:
  case ir::Node::Kind::Unexposed:
  default:
    v.kind = Value::Kind::Unknown;
    break;
  }
  return v;
}

std::string valueToString(const Value& v) {
  switch (v.kind) {
  case Value::Kind::Literal:
    return v.text;
  case Value::Kind::Symbol:
    return v.text;
  case Value::Kind::Op: {
    // Infix for binary (2 ops): "(a + b)"; prefix for unary: "(- a)".
    if (v.ops.size() == 2)
      return "(" + valueToString(v.ops[0]) + " " + v.text + " " + valueToString(v.ops[1]) + ")";
    std::string s = "(" + v.text;
    for (const Value& o : v.ops)
      s += " " + valueToString(o);
    return s + ")";
  }
  case Value::Kind::Index:
    if (v.ops.size() == 2)
      return "(" + valueToString(v.ops[0]) + "[" + valueToString(v.ops[1]) + "])";
    break;
  case Value::Kind::Member:
    if (!v.ops.empty())
      return "(" + valueToString(v.ops[0]) + "->" + v.text + ")";
    return std::string("(?->") + v.text + ")";
  case Value::Kind::Cast:
    if (!v.ops.empty())
      return "((" + ir::typeToString(v.type) + ") " + valueToString(v.ops[0]) + ")";
    break;
  case Value::Kind::Call: {
    std::string s = "(" + v.text;
    for (const Value& o : v.ops)
      s += " " + valueToString(o);
    return s + ")";
  }
  case Value::Kind::Unknown:
    break;
  }
  return "?";
}

} // namespace kagami::midend
