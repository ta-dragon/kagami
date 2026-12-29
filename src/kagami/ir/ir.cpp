#include "ir/ir.h"

#include <algorithm>

namespace kagami::ir {

// ---------------------------------------------------------------------------
// SourceLocation
// ---------------------------------------------------------------------------

std::string SourceLocation::str() const {
  if (!valid())
    return {};
  std::string out = file;
  out += ':';
  out += std::to_string(line);
  out += ':';
  out += std::to_string(col);
  return out;
}

// ---------------------------------------------------------------------------
// Type::kindName
// ---------------------------------------------------------------------------

const char* Type::kindName() const {
  switch (kind) {
  case Kind::Void:
    return "void";
  case Kind::Bool:
    return "bool";
  case Kind::Char:
    return "char";
  case Kind::SChar:
    return "signed char";
  case Kind::UChar:
    return "unsigned char";
  case Kind::Short:
    return "short";
  case Kind::UShort:
    return "unsigned short";
  case Kind::Int:
    return "int";
  case Kind::UInt:
    return "unsigned int";
  case Kind::Long:
    return "long";
  case Kind::ULong:
    return "unsigned long";
  case Kind::LongLong:
    return "long long";
  case Kind::ULongLong:
    return "unsigned long long";
  case Kind::Int128:
    return "__int128";
  case Kind::UInt128:
    return "unsigned __int128";
  case Kind::Float:
    return "float";
  case Kind::Double:
    return "double";
  case Kind::LongDouble:
    return "long double";
  case Kind::WChar:
    return "wchar_t";
  case Kind::Char16:
    return "char16_t";
  case Kind::Char32:
    return "char32_t";
  case Kind::Pointer:
    return "pointer";
  case Kind::Array:
    return "array";
  case Kind::ConstantArray:
    return "const array";
  case Kind::IncompleteArray:
    return "incomplete array";
  case Kind::Function:
    return "function";
  case Kind::Record:
    return "record";
  case Kind::Enum:
    return "enum";
  case Kind::Typedef:
    return "typedef";
  case Kind::Elaborated:
    return "elaborated";
  case Kind::Unresolved:
    return "unresolved";
  case Kind::Dependent:
    return "dependent";
  }
  return "?";
}

// ---------------------------------------------------------------------------
// Node::kindName / isDecl / isStmt
// ---------------------------------------------------------------------------

const char* Node::kindName() const {
  switch (kind) {
  case Kind::TranslationUnit:
    return "TranslationUnit";
  case Kind::Function:
    return "Function";
  case Kind::ParmVar:
    return "ParmVar";
  case Kind::Var:
    return "Var";
  case Kind::Field:
    return "Field";
  case Kind::Record:
    return "Record";
  case Kind::Enum:
    return "Enum";
  case Kind::EnumConstant:
    return "EnumConstant";
  case Kind::Typedef:
    return "Typedef";
  case Kind::Namespace:
    return "Namespace";
  case Kind::LinkageSpec:
    return "LinkageSpec";
  case Kind::Compound:
    return "CompoundStmt";
  case Kind::If:
    return "IfStmt";
  case Kind::While:
    return "WhileStmt";
  case Kind::DoWhile:
    return "DoWhileStmt";
  case Kind::For:
    return "ForStmt";
  case Kind::Switch:
    return "SwitchStmt";
  case Kind::Case:
    return "CaseStmt";
  case Kind::Default:
    return "DefaultStmt";
  case Kind::Return:
    return "ReturnStmt";
  case Kind::Break:
    return "BreakStmt";
  case Kind::Continue:
    return "ContinueStmt";
  case Kind::Goto:
    return "GotoStmt";
  case Kind::Label:
    return "LabelStmt";
  case Kind::DeclStmt:
    return "DeclStmt";
  case Kind::ExprStmt:
    return "ExprStmt";
  case Kind::NullStmt:
    return "NullStmt";
  case Kind::Attributed:
    return "AttributedStmt";
  case Kind::Binary:
    return "BinaryOp";
  case Kind::Unary:
    return "UnaryOp";
  case Kind::SizeOf:
    return "SizeOf";
  case Kind::Call:
    return "CallExpr";
  case Kind::MemberRef:
    return "MemberRefExpr";
  case Kind::ArraySubscript:
    return "ArraySubscriptExpr";
  case Kind::DeclRef:
    return "DeclRefExpr";
  case Kind::IntegerLiteral:
    return "IntegerLiteral";
  case Kind::FloatingLiteral:
    return "FloatingLiteral";
  case Kind::CharacterLiteral:
    return "CharacterLiteral";
  case Kind::StringLiteral:
    return "StringLiteral";
  case Kind::BoolLiteral:
    return "BoolLiteral";
  case Kind::ImplicitValueInit:
    return "ImplicitValueInitExpr";
  case Kind::Cast:
    return "CastExpr";
  case Kind::Construct:
    return "ConstructExpr";
  case Kind::InitList:
    return "InitListExpr";
  case Kind::ParenExpr:
    return "ParenExpr";
  case Kind::Unexposed:
    return "Unexposed";
  case Kind::NullLiteral:
    return "NullLiteral";
  case Kind::Conditional:
    return "ConditionalOperator";
  case Kind::New:
    return "NewExpr";
  case Kind::Delete:
    return "DeleteExpr";
  case Kind::Try:
    return "TryStmt";
  case Kind::Catch:
    return "CatchStmt";
  case Kind::Throw:
    return "ThrowExpr";
  case Kind::ForRange:
    return "ForRangeStmt";
  case Kind::Lambda:
    return "LambdaExpr";
  case Kind::MemberInit:
    return "MemberInit";
  }
  return "?";
}

bool Node::isDecl() const {
  switch (kind) {
  case Kind::Function:
  case Kind::ParmVar:
  case Kind::Var:
  case Kind::Field:
  case Kind::Record:
  case Kind::Enum:
  case Kind::EnumConstant:
  case Kind::Typedef:
  case Kind::Namespace:
  case Kind::LinkageSpec:
    return true;
  default:
    return false;
  }
}

bool Node::isStmt() const {
  switch (kind) {
  case Kind::Compound:
  case Kind::If:
  case Kind::While:
  case Kind::DoWhile:
  case Kind::For:
  case Kind::Switch:
  case Kind::Case:
  case Kind::Default:
  case Kind::Return:
  case Kind::Break:
  case Kind::Continue:
  case Kind::Goto:
  case Kind::Label:
  case Kind::DeclStmt:
  case Kind::ExprStmt:
  case Kind::NullStmt:
  case Kind::Attributed:
  case Kind::Try:
  case Kind::Catch:
  case Kind::ForRange:
    return true;
  default:
    return false;
  }
}

// ---------------------------------------------------------------------------
// Arena
// ---------------------------------------------------------------------------

Node* Arena::makeNode(Node::Kind kind, SourceLocation loc) {
  nodes_.push_back(std::make_unique<Node>());
  Node* n = nodes_.back().get();
  n->kind = kind;
  n->id = static_cast<int>(nodes_.size()) - 1;
  n->loc = std::move(loc);
  return n;
}

Type* Arena::makeType(Type::Kind kind) {
  types_.push_back(std::make_unique<Type>());
  Type* t = types_.back().get();
  t->kind = kind;
  return t;
}

// ---------------------------------------------------------------------------
// Lookup helpers
// ---------------------------------------------------------------------------

namespace {

void collectDeclsRecursive(Node* n, std::vector<Node*>& out) {
  if (!n)
    return;
  if (n->isDecl() && n->kind != Node::Kind::TranslationUnit)
    out.push_back(n);
  for (Node* k : n->kids)
    collectDeclsRecursive(k, out);
  for (Node* k : n->unevaluatedKids)
    collectDeclsRecursive(k, out);
  for (Node* k : n->localMethods)
    collectDeclsRecursive(k, out);
  collectDeclsRecursive(n->lambdaFn, out);
}

} // namespace

std::vector<Node*> collectFunctions(const TranslationUnit& tu) {
  std::vector<Node*> out;
  if (!tu.root)
    return out;
  std::vector<Node*> decls;
  collectDeclsRecursive(tu.root, decls);
  for (Node* d : decls) {
    if (d->kind == Node::Kind::Function)
      out.push_back(d);
  }
  return out;
}

Node* findDecl(const TranslationUnit& tu, std::string_view name) {
  if (!tu.root)
    return nullptr;
  std::vector<Node*> decls;
  collectDeclsRecursive(tu.root, decls);
  auto it = std::find_if(decls.begin(), decls.end(), [&](Node* d) { return d->name == name; });
  return it == decls.end() ? nullptr : *it;
}

std::string typeToString(const Type* t) {
  if (!t)
    return "?";
  if (!t->spelling.empty())
    return t->spelling;
  return t->kindName();
}

std::vector<Node*> walkPreorder(Node* root) {
  std::vector<Node*> out;
  if (!root)
    return out;
  std::vector<Node*> stack{root};
  // Pre-order via explicit stack (reverse push to keep order).
  while (!stack.empty()) {
    Node* n = stack.back();
    stack.pop_back();
    out.push_back(n);
    if (n->lambdaFn)
      stack.push_back(n->lambdaFn);
    for (auto it = n->localMethods.rbegin(); it != n->localMethods.rend(); ++it)
      stack.push_back(*it);
    for (auto it = n->refCaptures.rbegin(); it != n->refCaptures.rend(); ++it)
      stack.push_back(*it);
    for (auto it = n->unevaluatedKids.rbegin(); it != n->unevaluatedKids.rend(); ++it)
      stack.push_back(*it);
    for (auto it = n->kids.rbegin(); it != n->kids.rend(); ++it) {
      if (*it)
        stack.push_back(*it);
    }
  }
  return out;
}

const Node* stripWrappers(const Node* n) {
  while (n && (n->kind == Node::Kind::ParenExpr || n->kind == Node::Kind::Unexposed) &&
         n->kids.size() == 1 && n->kids.front()) {
    n = n->kids.front();
  }
  return n;
}

bool isNullConstant(const Node* n) {
  n = stripWrappers(n);
  if (!n)
    return false;
  if (n->kind == Node::Kind::NullLiteral)
    return true;
  if (n->kind == Node::Kind::IntegerLiteral)
    return n->intValue && *n->intValue == 0;
  if (n->kind == Node::Kind::Cast && n->type && n->type->isPointer && !n->kids.empty())
    return isNullConstant(n->kids.back());
  return false;
}

} // namespace kagami::ir