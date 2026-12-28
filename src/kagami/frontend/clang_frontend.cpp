#include "frontend/clang_frontend.h"

#include "core/path.h"

#include <clang-c/Index.h>

#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace kagami::frontend {
namespace {

// ---------------------------------------------------------------------------
// CXString helper
// ---------------------------------------------------------------------------

std::string cxstr(CXString s) {
  const char* c = clang_getCString(s);
  std::string out = c ? c : "";
  clang_disposeString(s);
  return out;
}

// ---------------------------------------------------------------------------
// Cursor / type hashing
// ---------------------------------------------------------------------------

struct CursorHash {
  size_t operator()(const CXCursor& c) const {
    auto h = std::hash<int>{}(static_cast<int>(c.kind));
    const auto mix = [&h](uintptr_t v) {
      h ^= std::hash<uintptr_t>{}(v) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    };
    mix(reinterpret_cast<uintptr_t>(c.data[0]));
    mix(reinterpret_cast<uintptr_t>(c.data[1]));
    mix(reinterpret_cast<uintptr_t>(c.data[2]));
    return h;
  }
};

struct CursorEq {
  bool operator()(const CXCursor& a, const CXCursor& b) const {
    return clang_equalCursors(a, b) != 0;
  }
};

struct TypeHash {
  size_t operator()(const CXType& t) const {
    auto h = std::hash<int>{}(static_cast<int>(t.kind));
    const auto mix = [&h](uintptr_t v) {
      h ^= std::hash<uintptr_t>{}(v) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
    };
    mix(reinterpret_cast<uintptr_t>(t.data[0]));
    mix(reinterpret_cast<uintptr_t>(t.data[1]));
    return h;
  }
};

struct TypeEq {
  bool operator()(const CXType& a, const CXType& b) const {
    return a.kind == b.kind && a.data[0] == b.data[0] && a.data[1] == b.data[1];
  }
};

// ---------------------------------------------------------------------------
// Kind classification (libclang CXCursorKind names — note the historical
// naming: ParmDecl, StructDecl/UnionDecl/ClassDecl, Constructor, ...)
// ---------------------------------------------------------------------------

bool isDeclKind(CXCursorKind k) {
  switch (k) {
  case CXCursor_FunctionDecl:
  case CXCursor_CXXMethod:
  case CXCursor_Constructor:
  case CXCursor_Destructor:
  case CXCursor_ConversionFunction:
  case CXCursor_FunctionTemplate:
  case CXCursor_ParmDecl:
  case CXCursor_VarDecl:
  case CXCursor_FieldDecl:
  case CXCursor_StructDecl:
  case CXCursor_UnionDecl:
  case CXCursor_ClassDecl:
  case CXCursor_ClassTemplate:
  case CXCursor_EnumDecl:
  case CXCursor_EnumConstantDecl:
  case CXCursor_TypedefDecl:
  case CXCursor_Namespace:
  case CXCursor_LinkageSpec:
    return true;
  default:
    return false;
  }
}

// Children that are never meaningful IR content (references, access
// specifiers, template parameters, using declarations, ...).
bool isSkippedChild(CXCursorKind ck) {
  switch (ck) {
  case CXCursor_CXXAccessSpecifier:
  case CXCursor_CXXBaseSpecifier:
  case CXCursor_TemplateTypeParameter:
  case CXCursor_NonTypeTemplateParameter:
  case CXCursor_TemplateTemplateParameter:
  case CXCursor_TypeRef:
  case CXCursor_LabelRef:
  case CXCursor_MemberRef:
  case CXCursor_NamespaceRef:
  case CXCursor_OverloadedDeclRef:
  case CXCursor_VariableRef:
  case CXCursor_UsingDirective:
  case CXCursor_UsingDeclaration:
  case CXCursor_TypeAliasDecl:
  case CXCursor_StaticAssert:
  case CXCursor_FriendDecl:
  case CXCursor_ConceptDecl:
    return true;
  default:
    return false;
  }
}

ir::Type::Kind mapTypeKind(CXTypeKind k) {
  using K = ir::Type::Kind;
  switch (k) {
  case CXType_Void:
    return K::Void;
  case CXType_Bool:
    return K::Bool;
  case CXType_Char_U:
  case CXType_UChar:
    return K::UChar;
  case CXType_Char_S:
  case CXType_SChar:
    return K::SChar;
  case CXType_Char16:
    return K::Char16;
  case CXType_Char32:
    return K::Char32;
  case CXType_WChar:
    return K::WChar;
  case CXType_Short:
    return K::Short;
  case CXType_UShort:
    return K::UShort;
  case CXType_Int:
    return K::Int;
  case CXType_UInt:
    return K::UInt;
  case CXType_Long:
    return K::Long;
  case CXType_ULong:
    return K::ULong;
  case CXType_LongLong:
    return K::LongLong;
  case CXType_ULongLong:
    return K::ULongLong;
  case CXType_Int128:
    return K::Int128;
  case CXType_UInt128:
    return K::UInt128;
  case CXType_Float:
    return K::Float;
  case CXType_Double:
    return K::Double;
  case CXType_LongDouble:
    return K::LongDouble;
  case CXType_Pointer:
  case CXType_BlockPointer:
  case CXType_LValueReference:
  case CXType_RValueReference:
    return K::Pointer;
  case CXType_ConstantArray:
    return K::ConstantArray;
  case CXType_IncompleteArray:
    return K::IncompleteArray;
  case CXType_VariableArray:
  case CXType_DependentSizedArray:
    return K::Array;
  case CXType_FunctionProto:
  case CXType_FunctionNoProto:
    return K::Function;
  case CXType_Record:
    return K::Record;
  case CXType_Enum:
    return K::Enum;
  case CXType_Typedef:
    return K::Typedef;
  case CXType_Elaborated:
  case CXType_Attributed:
    return K::Elaborated;
  case CXType_Auto:
    return K::Dependent;
  case CXType_Dependent:
    return K::Dependent;
  case CXType_Unexposed:
    return K::Unresolved;
  default:
    return K::Unresolved;
  }
}

std::string cursorKindNameBuf(CXCursorKind k) {
  switch (k) {
  case CXCursor_UnexposedStmt:
    return "UnexposedStmt";
  case CXCursor_UnexposedExpr:
    return "UnexposedExpr";
  case CXCursor_UnexposedDecl:
    return "UnexposedDecl";
  case CXCursor_StmtExpr:
    return "StmtExpr";
  case CXCursor_CXXTryStmt:
    return "CXXTryStmt";
  case CXCursor_CXXCatchStmt:
    return "CXXCatchStmt";
  case CXCursor_CXXForRangeStmt:
    return "CXXForRangeStmt";
  case CXCursor_CXXThrowExpr:
    return "CXXThrowExpr";
  case CXCursor_CXXNewExpr:
    return "CXXNewExpr";
  case CXCursor_CXXDeleteExpr:
    return "CXXDeleteExpr";
  case CXCursor_CXXThisExpr:
    return "CXXThisExpr";
  case CXCursor_CXXNullPtrLiteralExpr:
    return "CXXNullPtrLiteralExpr";
  case CXCursor_ConditionalOperator:
    return "ConditionalOperator";
  case CXCursor_CompoundAssignOperator:
    return "CompoundAssignOperator";
  case CXCursor_LambdaExpr:
    return "LambdaExpr";
  case CXCursor_PackExpansionExpr:
    return "PackExpansionExpr";
  case CXCursor_SizeOfPackExpr:
    return "SizeOfPackExpr";
  case CXCursor_CXXTypeidExpr:
    return "CXXTypeidExpr";
  case CXCursor_CXXParenListInitExpr:
    return "CXXParenListInitExpr";
  case CXCursor_PackIndexingExpr:
    return "PackIndexingExpr";
  case CXCursor_CompoundLiteralExpr:
    return "CompoundLiteralExpr";
  case CXCursor_AddrLabelExpr:
    return "AddrLabelExpr";
  case CXCursor_IndirectGotoStmt:
    return "IndirectGotoStmt";
  case CXCursor_SEHTryStmt:
    return "SEHTryStmt";
  case CXCursor_SEHExceptStmt:
    return "SEHExceptStmt";
  case CXCursor_SEHFinallyStmt:
    return "SEHFinallyStmt";
  case CXCursor_GenericSelectionExpr:
    return "GenericSelectionExpr";
  case CXCursor_GNUNullExpr:
    return "GNUNullExpr";
  case CXCursor_ArraySectionExpr:
    return "ArraySectionExpr";
  case CXCursor_ConceptSpecializationExpr:
    return "ConceptSpecializationExpr";
  case CXCursor_RequiresExpr:
    return "RequiresExpr";
  default:
    break;
  }
  return "CursorKind#" + std::to_string(static_cast<int>(k));
}

std::string stripTagPrefix(const std::string& spelling) {
  // "struct Point" -> "Point", "enum class Color" -> "Color"
  static const char* prefixes[] = {"struct ", "union ",    "class ", "enum class ",
                                   "enum ",   "typename ", "const ", "volatile "};
  std::string s = spelling;
  for (const char* p : prefixes) {
    size_t plen = std::string(p).size();
    if (s.size() > plen && s.compare(0, plen, p) == 0) {
      return s.substr(plen);
    }
  }
  return s;
}

long long parseIntegerLiteral(const std::string& text) {
  std::string s = text;
  while (!s.empty()) {
    char c = s.back();
    if (c == 'u' || c == 'U' || c == 'l' || c == 'L')
      s.pop_back();
    else
      break;
  }
  const char* p = s.c_str();
  unsigned long long v = std::strtoull(p, nullptr, 0);
  return static_cast<long long>(v);
}

double parseDoubleLiteral(const std::string& text) {
  std::string s = text;
  if (!s.empty() && (s.back() == 'f' || s.back() == 'F'))
    s.pop_back();
  return std::strtod(s.c_str(), nullptr);
}

std::string firstWord(const std::string& s) {
  size_t i = 0;
  while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
    ++i;
  size_t j = i;
  while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j])))
    ++j;
  return s.substr(i, j - i);
}

bool kagamiTrace() {
  static const bool on = std::getenv("KAGAMI_TRACE") != nullptr;
  return on;
}

void trace(const char* fmt, ...) {
  if (!kagamiTrace())
    return;
  va_list ap;
  va_start(ap, fmt);
  std::vfprintf(stderr, fmt, ap);
  va_end(ap);
  std::fflush(stderr);
}

ir::SourceLocation locOfLocation(CXSourceLocation loc) {
  ir::SourceLocation out;
  CXFile file = nullptr;
  unsigned line = 0, col = 0, offset = 0;
  if (clang_equalLocations(loc, clang_getNullLocation())) {
    CXString fn{};
    clang_getPresumedLocation(loc, &fn, &line, &col);
    out.file = cxstr(fn);
  } else {
    clang_getSpellingLocation(loc, &file, &line, &col, &offset);
    if (file)
      out.file = cxstr(clang_getFileName(file));
  }
  out.line = line;
  out.col = col;
  out.offset = offset;
  return out;
}

// ---------------------------------------------------------------------------
// Lowering
// ---------------------------------------------------------------------------

class Lowering {
 public:
  Lowering(ir::Arena& arena, CXTranslationUnit tu, std::unordered_set<uint32_t>* cov = nullptr)
      : arena_(arena), tu_(tu), cov_(cov) {}

  ir::Node* run(CXCursor tuCursor) {
    auto* n = arena_.makeNode(ir::Node::Kind::TranslationUnit);
    for (CXCursor child : childrenOf(tuCursor)) {
      if (auto* kid = lowerCursor(child))
        n->kids.push_back(kid);
    }
    return n;
  }

 private:
  ir::Arena& arena_;
  CXTranslationUnit tu_;
  std::unordered_set<uint32_t>* cov_; ///< Fuzz coverage sink (may be null)
  std::unordered_map<CXCursor, ir::Node*, CursorHash, CursorEq> declNodes_;
  std::unordered_map<CXType, ir::Type*, TypeHash, TypeEq> typeMemo_;
  /// USR → node for definitions lowered on demand from DeclRefExpr. The
  /// cursor returned by clang_getCursorDefinition is not identical to the
  /// cursor seen during TU traversal, so declNodes_ alone misses and every
  /// reference would re-lower the whole callee body (quadratic blowup —
  /// found on sqlite3.c by the sample/fuzz pipeline).
  std::unordered_map<std::string, ir::Node*> defMemo_;

  // --- helpers -------------------------------------------------------------

  void cov(int ns, int kind) {
    if (cov_)
      cov_->insert((static_cast<uint32_t>(ns) << 24) | static_cast<uint32_t>(kind));
  }

  ir::SourceLocation locOf(CXCursor c) { return locOfLocation(clang_getCursorLocation(c)); }

  ir::Node* mk(ir::Node::Kind k, CXCursor c) {
    cov(3, static_cast<int>(k));
    return arena_.makeNode(k, locOf(c));
  }

  std::vector<CXCursor> childrenOf(CXCursor c) {
    std::vector<CXCursor> out;
    clang_visitChildren(
        c,
        +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
          static_cast<std::vector<CXCursor>*>(data)->push_back(child);
          return CXChildVisit_Continue;
        },
        &out);
    return out;
  }

  std::string tokenText(CXCursor c) {
    CXSourceRange r = clang_getCursorExtent(c);
    CXToken* tokens = nullptr;
    unsigned n = 0;
    clang_tokenize(tu_, r, &tokens, &n);
    std::string out;
    for (unsigned i = 0; i < n; ++i) {
      out += cxstr(clang_getTokenSpelling(tu_, tokens[i]));
    }
    if (tokens)
      clang_disposeTokens(tu_, tokens, n);
    return out;
  }

  /// Operator text from the token span ADJACENT to the child cursors.
  /// clang_getCursorSpelling on operator cursors can internally tokenize the
  /// whole extent (the entire subexpression for nested operators) → O(n²) on
  /// big TUs (sqlite3.c). The adjacent span is one or two tokens:
  ///   binary:  between end(child[0]) and start(child[1])
  ///   unary:   prefix → before child[0]; postfix → after child[0]
  std::string opTextAdjacent(CXCursor c, const std::vector<CXCursor>& kids) {
    CXSourceLocation s{}, e{};
    bool have = false;
    if (kids.size() >= 2) {
      s = clang_getRangeEnd(clang_getCursorExtent(kids[0]));
      e = clang_getRangeStart(clang_getCursorExtent(kids[1]));
      have = true;
    } else if (kids.size() == 1) {
      CXSourceRange ext = clang_getCursorExtent(c);
      CXSourceRange kx = clang_getCursorExtent(kids[0]);
      if (clang_equalLocations(clang_getRangeStart(ext), clang_getRangeStart(kx))) {
        // Postfix: extent starts at the operand ("x++"), operator after.
        s = clang_getRangeEnd(kx);
        e = clang_getRangeEnd(ext);
      } else {
        // Prefix: operator before the operand ("&x", "!x", "-x").
        s = clang_getRangeStart(ext);
        e = clang_getRangeStart(kx);
      }
      have = true;
    }
    if (have) {
      CXSourceRange r = clang_getRange(s, e);
      if (trace_) {
        unsigned sl = 0, sc = 0, el = 0, ec = 0;
        clang_getPresumedLocation(s, nullptr, &sl, &sc);
        clang_getPresumedLocation(e, nullptr, &el, &ec);
        std::fprintf(stderr, "[optext] kids=%d s=%u:%u e=%u:%u\n", static_cast<int>(kids.size()),
                     sl, sc, el, ec);
      }
      CXToken* tokens = nullptr;
      unsigned n = 0;
      clang_tokenize(tu_, r, &tokens, &n);
      std::string out;
      for (unsigned i = 0; i < n && i < 3; ++i) {
        // clang_tokenize's range is end-INCLUSIVE for the token at e: the
        // token sitting at e is the next operand, not the operator.
        if (clang_equalLocations(clang_getTokenLocation(tu_, tokens[i]), e))
          break;
        out += cxstr(clang_getTokenSpelling(tu_, tokens[i]));
      }
      if (tokens)
        clang_disposeTokens(tu_, tokens, n);
      if (!out.empty())
        return out;
    }
    return cxstr(clang_getCursorSpelling(c)); // fallback
  }

  static unsigned startOffset(CXSourceLocation loc) {
    unsigned offset = 0;
    clang_getExpansionLocation(loc, nullptr, nullptr, nullptr, &offset);
    return offset;
  }

  /// Offsets of the ';' directly inside the parentheses of a statement header,
  /// looking from the start of `c` up to the start of `until`.
  std::vector<unsigned> headerSemicolons(CXCursor c, CXCursor until) {
    CXSourceRange r = clang_getRange(clang_getRangeStart(clang_getCursorExtent(c)),
                                     clang_getRangeStart(clang_getCursorExtent(until)));
    CXToken* tokens = nullptr;
    unsigned n = 0;
    clang_tokenize(tu_, r, &tokens, &n);
    std::vector<unsigned> out;
    int depth = 0;
    for (unsigned i = 0; i < n; ++i) {
      const std::string t = cxstr(clang_getTokenSpelling(tu_, tokens[i]));
      if (t == "(" || t == "{" || t == "[")
        ++depth;
      else if (t == ")" || t == "}" || t == "]")
        --depth;
      else if (t == ";" && depth == 1)
        out.push_back(startOffset(clang_getTokenLocation(tu_, tokens[i])));
    }
    if (tokens)
      clang_disposeTokens(tu_, tokens, n);
    return out;
  }

  /// "i" / "c" / "n" for each for-loop part that is present ("" if unknown).
  std::string forRoles(CXCursor c, const std::vector<CXCursor>& kids) {
    const auto semis = headerSemicolons(c, kids.back());
    std::string roles;
    for (size_t i = 0; semis.size() == 2 && i + 1 < kids.size(); ++i) {
      const unsigned at = startOffset(clang_getRangeStart(clang_getCursorExtent(kids[i])));
      roles += at < semis[0] ? 'i' : at < semis[1] ? 'c' : 'n';
    }
    return roles;
  }

  std::string gotoLabelName(CXCursor c) {
    // GotoStmt's child is a LabelRef cursor whose spelling is the label.
    for (CXCursor child : childrenOf(c)) {
      std::string s = cxstr(clang_getCursorSpelling(child));
      if (!s.empty() && s != "goto")
        return s;
    }
    std::string s = cxstr(clang_getCursorSpelling(c));
    if (!s.empty() && s != "goto")
      return s;
    // Token fallback: "goto <label> ;" — take the second word.
    std::string text = tokenText(c);
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
      ++i;
    size_t j = i;
    while (j < text.size() && !std::isspace(static_cast<unsigned char>(text[j])))
      ++j;
    return text.substr(i, j - i);
  }

  // --- types ---------------------------------------------------------------

  ir::Type* lowerType(CXType t) {
    auto it = typeMemo_.find(t);
    if (it != typeMemo_.end())
      return it->second;

    cov(2, static_cast<int>(t.kind));
    ir::Type* type = arena_.makeType(ir::Type::Kind::Unresolved);
    typeMemo_[t] = type; // memo before recursion (self-referential records)
    type->spelling = cxstr(clang_getTypeSpelling(t));
    type->kind = mapTypeKind(t.kind);
    trace("[lt] enter kind=%d spelling=%s\n", static_cast<int>(t.kind), type->spelling.c_str());

    switch (t.kind) {
    case CXType_Pointer:
    case CXType_BlockPointer:
    case CXType_LValueReference:
    case CXType_RValueReference:
      type->pointee = lowerType(clang_getPointeeType(t));
      break;
    case CXType_ConstantArray:
    case CXType_IncompleteArray:
    case CXType_VariableArray:
    case CXType_DependentSizedArray: {
      type->elementType = lowerType(clang_getElementType(t));
      long long n = clang_getNumElements(t);
      if (n >= 0)
        type->arraySize = static_cast<uint64_t>(n);
      break;
    }
    case CXType_FunctionProto:
    case CXType_FunctionNoProto: {
      type->returnType = lowerType(clang_getResultType(t));
      int nargs = clang_getNumArgTypes(t);
      trace("[type] %s nargs=%d\n", type->spelling.c_str(), nargs);
      for (int i = 0; i < nargs; ++i) {
        type->paramTypes.push_back(lowerType(clang_getArgType(t, static_cast<unsigned>(i))));
      }
      break;
    }
    case CXType_Typedef:
    case CXType_Elaborated:
    case CXType_Attributed:
    case CXType_Auto:
      type->base = lowerType(clang_getCanonicalType(t));
      break;
    default:
      break;
    }

    if (type->kind == ir::Type::Kind::Record || type->kind == ir::Type::Kind::Enum) {
      type->name = stripTagPrefix(type->spelling);
    } else if (type->kind == ir::Type::Kind::Typedef) {
      type->name = type->spelling;
    }

    // Size/align queries: only for types whose CANONICAL kind is a known
    // object type. Error types (undeclared identifiers), bound member
    // function types and other unexposed/dependent shapes crash
    // clang_Type_getSizeOf/AlignOf (found by the fuzz harness).
    {
      CXType canon = clang_getCanonicalType(t);
      bool queryable = false;
      switch (canon.kind) {
      case CXType_Bool:
      case CXType_Char_S:
      case CXType_Char_U:
      case CXType_WChar:
      case CXType_Char16:
      case CXType_Char32:
      case CXType_SChar:
      case CXType_UChar:
      case CXType_Short:
      case CXType_UShort:
      case CXType_Int:
      case CXType_UInt:
      case CXType_Long:
      case CXType_ULong:
      case CXType_LongLong:
      case CXType_ULongLong:
      case CXType_Int128:
      case CXType_UInt128:
      case CXType_Float:
      case CXType_Double:
      case CXType_LongDouble:
      case CXType_Pointer:
      case CXType_LValueReference:
      case CXType_RValueReference:
      case CXType_Record:
      case CXType_Enum:
      case CXType_ConstantArray:
      case CXType_IncompleteArray:
      case CXType_VariableArray:
        queryable = true;
        break;
      default:
        break;
      }
      if (queryable) {
        long long sz = clang_Type_getSizeOf(t);
        long long al = clang_Type_getAlignOf(t);
        if (sz > 0)
          type->sizeBytes = static_cast<unsigned>(sz);
        if (al > 0)
          type->alignBytes = static_cast<unsigned>(al);
      }
    }
    return type;
  }

  // --- children ------------------------------------------------------------

  void lowerChildren(ir::Node* n, CXCursor c) { lowerChildList(n, childrenOf(c)); }

  void lowerChildList(ir::Node* n, const std::vector<CXCursor>& kids) {
    for (CXCursor child : kids) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (isSkippedChild(ck))
        continue;
      if (isDeclKind(ck)) {
        // A child that is an already-mapped decl is a reference, not a nested
        // declaration (e.g. DeclRefExpr -> referenced decl).
        if (declNodes_.find(child) != declNodes_.end())
          continue;
      }
      if (auto* kid = lowerCursor(child))
        n->kids.push_back(kid);
    }
  }

  // --- declarations ----------------------------------------------------------

  void setFunctionRole(ir::Node* n, CXCursor c) {
    const std::string name = n->name;
    if (name == "main" || name == "WinMain" || name == "DllMain" || name == "SDL_main")
      n->isEntry = true;
    switch (clang_getCursorLinkage(c)) {
    case CXLinkage_External:
    case CXLinkage_Invalid:
      // Unknown linkage is conservatively an exported root; static and
      // anonymous-namespace functions remain whole-TU candidates.
      n->isExported = true;
      break;
    case CXLinkage_Internal:
    case CXLinkage_NoLinkage:
    case CXLinkage_UniqueExternal:
      n->isInternal = true;
      break;
    }
  }

  ir::Node* lowerFunction(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Function, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    setFunctionRole(n, c);
    declNodes_[c] = n;
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (ck == CXCursor_ParmDecl || ck == CXCursor_CompoundStmt) {
        if (auto* kid = lowerCursor(child))
          n->kids.push_back(kid);
      }
      // Other children (mem-init lists, etc.) are skipped in v0.
    }
    return n;
  }

  ir::Node* lowerRecord(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Record, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    declNodes_[c] = n;
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      switch (ck) {
      case CXCursor_FieldDecl:
      case CXCursor_StructDecl:
      case CXCursor_UnionDecl:
      case CXCursor_ClassDecl:
      case CXCursor_CXXMethod:
      case CXCursor_Constructor:
      case CXCursor_Destructor:
      case CXCursor_ConversionFunction:
        if (auto* kid = lowerCursor(child))
          n->kids.push_back(kid);
        break;
      default:
        break;
      }
    }
    return n;
  }

  /// Templates: libclang may nest the inner decl as a child; adopt it when
  /// present, otherwise build from the template cursor itself.
  ir::Node* lowerTemplate(CXCursor c, bool asRecord) {
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      CXCursorKind want = asRecord ? CXCursor_ClassDecl : CXCursor_FunctionDecl;
      if (ck == want)
        return lowerCursor(child);
    }
    if (asRecord)
      return lowerRecord(c);
    auto* n = mk(ir::Node::Kind::Function, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    setFunctionRole(n, c);
    declNodes_[c] = n;
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (ck == CXCursor_ParmDecl || ck == CXCursor_CompoundStmt) {
        if (auto* kid = lowerCursor(child))
          n->kids.push_back(kid);
      }
    }
    return n;
  }

  // --- cursor dispatch -----------------------------------------------------

  bool trace_ = [] {
    static const bool on = std::getenv("KAGAMI_TRACE") != nullptr;
    return on;
  }();

  ir::Node* lowerCursor(CXCursor c) {
    using K = ir::Node::Kind;
    cov(1, clang_getCursorKind(c));
    if (trace_) {
      std::fprintf(stderr, "[lower] kind=%d name=%s\n", static_cast<int>(clang_getCursorKind(c)),
                   cxstr(clang_getCursorSpelling(c)).c_str());
    }
    switch (clang_getCursorKind(c)) {
    case CXCursor_TranslationUnit: {
      auto* n = mk(K::TranslationUnit, c);
      for (CXCursor child : childrenOf(c)) {
        if (auto* kid = lowerCursor(child))
          n->kids.push_back(kid);
      }
      return n;
    }
    case CXCursor_FunctionDecl:
    case CXCursor_CXXMethod:
    case CXCursor_Constructor:
    case CXCursor_Destructor:
    case CXCursor_ConversionFunction:
      return lowerFunction(c);
    case CXCursor_FunctionTemplate:
      return lowerTemplate(c, /*asRecord=*/false);
    case CXCursor_ParmDecl: {
      auto* n = mk(K::ParmVar, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declNodes_[c] = n;
      return n;
    }
    case CXCursor_VarDecl: {
      auto* n = mk(K::Var, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declNodes_[c] = n;
      lowerChildren(n, c); // initializer
      return n;
    }
    case CXCursor_FieldDecl: {
      auto* n = mk(K::Field, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declNodes_[c] = n;
      return n;
    }
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl:
    case CXCursor_ClassDecl:
      return lowerRecord(c);
    case CXCursor_ClassTemplate:
      return lowerTemplate(c, /*asRecord=*/true);
    case CXCursor_EnumDecl: {
      auto* n = mk(K::Enum, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declNodes_[c] = n;
      for (CXCursor child : childrenOf(c)) {
        if (clang_getCursorKind(child) == CXCursor_EnumConstantDecl) {
          if (auto* kid = lowerCursor(child))
            n->kids.push_back(kid);
        }
      }
      return n;
    }
    case CXCursor_EnumConstantDecl: {
      auto* n = mk(K::EnumConstant, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      n->intValue = clang_getEnumConstantDeclValue(c);
      declNodes_[c] = n;
      return n;
    }
    case CXCursor_TypedefDecl: {
      auto* n = mk(K::Typedef, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declNodes_[c] = n;
      return n;
    }
    case CXCursor_Namespace: {
      auto* n = mk(K::Namespace, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      declNodes_[c] = n;
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_LinkageSpec: {
      auto* n = mk(K::LinkageSpec, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      declNodes_[c] = n;
      lowerChildren(n, c);
      return n;
    }
    // --- statements ------------------------------------------------------
    case CXCursor_CompoundStmt: {
      auto* n = mk(K::Compound, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_IfStmt:
    case CXCursor_WhileStmt:
    case CXCursor_DoStmt:
    case CXCursor_ForStmt:
    case CXCursor_SwitchStmt: {
      K k = K::Unexposed;
      switch (clang_getCursorKind(c)) {
      case CXCursor_IfStmt:
        k = K::If;
        break;
      case CXCursor_WhileStmt:
        k = K::While;
        break;
      case CXCursor_DoStmt:
        k = K::DoWhile;
        break;
      case CXCursor_ForStmt:
        k = K::For;
        break;
      default:
        k = K::Switch;
        break;
      }
      auto* n = mk(k, c);
      const auto kids = childrenOf(c);
      lowerChildList(n, kids);
      // The CFG cannot tell from the kids which parts are present.
      if (k == K::For && (kids.size() == 2 || kids.size() == 3))
        n->stringValue = forRoles(c, kids);
      if (k == K::If && kids.size() >= 3 && !headerSemicolons(c, kids[1]).empty())
        n->stringValue = "i"; // C++17 init statement
      return n;
    }
    case CXCursor_CaseStmt: {
      auto* n = mk(K::Case, c);
      for (CXCursor child : childrenOf(c)) {
        if (auto* kid = lowerCursor(child)) {
          n->kids.push_back(kid);
          if (kid->kind == K::IntegerLiteral && !n->intValue)
            n->intValue = kid->intValue;
        }
      }
      return n;
    }
    case CXCursor_DefaultStmt: {
      auto* n = mk(K::Default, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_ReturnStmt:
    case CXCursor_BreakStmt:
    case CXCursor_ContinueStmt: {
      K k = K::Return;
      switch (clang_getCursorKind(c)) {
      case CXCursor_ReturnStmt:
        k = K::Return;
        break;
      case CXCursor_BreakStmt:
        k = K::Break;
        break;
      default:
        k = K::Continue;
        break;
      }
      auto* n = mk(k, c);
      lowerChildren(n, c); // return value expression
      return n;
    }
    case CXCursor_GotoStmt: {
      auto* n = mk(K::Goto, c);
      n->name = gotoLabelName(c);
      return n;
    }
    case CXCursor_LabelStmt: {
      auto* n = mk(K::Label, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      lowerChildren(n, c); // sub-statement
      return n;
    }
    case CXCursor_DeclStmt: {
      auto* n = mk(K::DeclStmt, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_NullStmt:
      return mk(K::NullStmt, c);
    // --- expressions -----------------------------------------------------
    case CXCursor_BinaryOperator:
    case CXCursor_CompoundAssignOperator: {
      auto* n = mk(K::Binary, c);
      auto kids = childrenOf(c);
      n->opSpelling = opTextAdjacent(c, kids);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildList(n, kids);
      return n;
    }
    case CXCursor_UnaryOperator: {
      auto* n = mk(K::Unary, c);
      auto kids = childrenOf(c);
      n->opSpelling = opTextAdjacent(c, kids);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildList(n, kids);
      return n;
    }
    case CXCursor_UnaryExpr: {
      // sizeof / alignof (libclang name for UnaryExprOrTypeTraitExpr).
      auto* n = mk(K::SizeOf, c);
      auto kids = childrenOf(c);
      n->opSpelling = opTextAdjacent(c, kids);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildList(n, kids);
      return n;
    }
    case CXCursor_CallExpr: {
      auto* n = mk(K::Call, c);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_MemberRefExpr: {
      auto* n = mk(K::MemberRef, c);
      n->type = lowerType(clang_getCursorType(c));
      for (CXCursor child : childrenOf(c)) {
        if (clang_getCursorKind(child) == CXCursor_FieldDecl) {
          n->name = cxstr(clang_getCursorSpelling(child));
        }
      }
      if (n->name.empty()) {
        // No children exposed (LLVM 23): resolve the member via definition.
        CXCursor def = clang_getCursorDefinition(c);
        if (clang_getCursorKind(def) == CXCursor_FieldDecl) {
          n->name = cxstr(clang_getCursorSpelling(def));
        }
      }
      lowerChildren(n, c); // base expression
      return n;
    }
    case CXCursor_ArraySubscriptExpr: {
      auto* n = mk(K::ArraySubscript, c);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_DeclRefExpr: {
      auto* n = mk(K::DeclRef, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      auto kids = childrenOf(c);
      for (CXCursor child : kids) {
        if (isDeclKind(clang_getCursorKind(child))) {
          auto it = declNodes_.find(child);
          if (it != declNodes_.end()) {
            n->refId = it->second->id;
            break;
          }
        }
      }
      if (n->refId < 0) {
        // LLVM 23 libclang exposes no children on DeclRefExpr; resolve via
        // the cursor definition instead. Cheap path first: the def cursor
        // usually matches a decl already lowered during TU traversal.
        // Otherwise memoize by USR — the def cursor is not identical to the
        // traversal cursor, so without the memo every reference would
        // re-lower the whole callee body (quadratic blowup — found on
        // sqlite3.c by the sample/fuzz pipeline).
        CXCursor def = clang_getCursorDefinition(c);
        CXCursorKind dk = clang_getCursorKind(def);
        if (dk != CXCursor_NoDeclFound && dk != CXCursor_InvalidCode &&
            dk != CXCursor_NotImplemented) {
          auto it = declNodes_.find(def);
          if (it != declNodes_.end()) {
            n->refId = it->second->id;
          } else {
            std::string usr = cxstr(clang_getCursorUSR(def));
            auto memo = defMemo_.find(usr);
            if (!usr.empty() && memo != defMemo_.end()) {
              n->refId = memo->second->id;
            } else if (isDeclKind(dk)) {
              // Forward reference: lower the definition now.
              if (auto* dn = lowerCursor(def)) {
                n->refId = dn->id;
                if (!usr.empty())
                  defMemo_[usr] = dn;
              }
            }
          }
        }
      }
      return n;
    }
    case CXCursor_IntegerLiteral: {
      auto* n = mk(K::IntegerLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      std::string text = tokenText(c);
      n->stringValue = text;
      n->intValue = parseIntegerLiteral(text);
      return n;
    }
    case CXCursor_FloatingLiteral: {
      auto* n = mk(K::FloatingLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      std::string text = tokenText(c);
      n->stringValue = text;
      n->floatValue = parseDoubleLiteral(text);
      return n;
    }
    case CXCursor_CharacterLiteral: {
      auto* n = mk(K::CharacterLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      n->stringValue = tokenText(c);
      return n;
    }
    case CXCursor_StringLiteral: {
      auto* n = mk(K::StringLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      n->stringValue = tokenText(c); // includes quotes in v0
      return n;
    }
    case CXCursor_CXXBoolLiteralExpr: {
      auto* n = mk(K::BoolLiteral, c);
      std::string text = tokenText(c);
      n->stringValue = text;
      n->intValue = (text == "true") ? 1 : 0;
      n->type = lowerType(clang_getCursorType(c));
      return n;
    }
    case CXCursor_CStyleCastExpr:
    case CXCursor_CXXStaticCastExpr:
    case CXCursor_CXXConstCastExpr:
    case CXCursor_CXXDynamicCastExpr:
    case CXCursor_CXXReinterpretCastExpr:
    case CXCursor_CXXFunctionalCastExpr: {
      auto* n = mk(K::Cast, c);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_InitListExpr: {
      auto* n = mk(K::InitList, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_ParenExpr: {
      auto* n = mk(K::ParenExpr, c);
      lowerChildren(n, c);
      return n;
    }
    default: {
      auto* n = mk(K::Unexposed, c);
      n->name = cursorKindNameBuf(clang_getCursorKind(c));
      // Preserve structure for opaque expressions/statements when possible.
      CXCursorKind ck = clang_getCursorKind(c);
      if (ck == CXCursor_UnexposedExpr || ck == CXCursor_UnexposedStmt) {
        lowerChildren(n, c);
      }
      return n;
    }
    }
  }
};

} // namespace

// ---------------------------------------------------------------------------
// ClangFrontend
// ---------------------------------------------------------------------------

ParseResult ClangFrontend::parse(const std::string& path, const ParseOptions& opts) {
  ParseResult res;
  std::unordered_set<uint32_t> covSet;

  std::error_code ec;
  const std::filesystem::path fsPath = core::toFsPath(path);
  if (std::filesystem::is_regular_file(fsPath, ec) && !std::ifstream(fsPath, std::ios::binary)) {
    res.error = "cannot read " + path;
    res.errors.push_back({"fatal", path, 0, 0, "cannot read file"});
    return res;
  }

  CXIndex index = clang_createIndex(0, 0);

  std::vector<const char*> args;
  args.reserve(opts.clangArgs.size());
  for (const auto& a : opts.clangArgs)
    args.push_back(a.c_str());

  unsigned flags = CXTranslationUnit_None;
  if (opts.keepGoing)
    flags |= CXTranslationUnit_KeepGoing;

  CXTranslationUnit tu = clang_parseTranslationUnit(
      index, path.c_str(), args.data(), static_cast<int>(args.size()), nullptr, 0, flags);
  if (!tu) {
    res.error = "clang_parseTranslationUnit failed: " + path;
    res.errors.push_back({"fatal", path, 0, 0, "clang_parseTranslationUnit failed"});
    clang_disposeIndex(index);
    return res;
  }

  res.tu.arena = std::make_unique<ir::Arena>();
  res.tu.file = path;
  for (const auto& a : opts.clangArgs) {
    if (a.rfind("--std=", 0) == 0)
      res.tu.std = a.substr(5);
  }

  CXCursor tuCursor = clang_getTranslationUnitCursor(tu);
  switch (clang_getCursorLanguage(tuCursor)) {
  case CXLanguage_C:
    res.tu.lang = "c";
    break;
  case CXLanguage_ObjC:
    res.tu.lang = "objc";
    break;
  case CXLanguage_CPlusPlus:
    res.tu.lang = "c++";
    break;
  default:
    res.tu.lang = "other";
    break;
  }
  if (res.tu.lang == "other") {
    // Extension fallback.
    auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
      std::string ext = path.substr(dot);
      for (auto& ch : ext)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      if (ext == ".c" || ext == ".h") {
        res.tu.lang = "c";
      } else if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c++" || ext == ".hpp" ||
                 ext == ".hh" || ext == ".hxx") {
        res.tu.lang = "c++";
      }
    }
  }

  Lowering lowering(*res.tu.arena, tu, &covSet);
  res.tu.root = lowering.run(tuCursor);
  res.coverage.assign(covSet.begin(), covSet.end());
  std::sort(res.coverage.begin(), res.coverage.end());

  unsigned n = clang_getNumDiagnostics(tu);
  for (unsigned i = 0; i < n; ++i) {
    CXDiagnostic d = clang_getDiagnostic(tu, i);
    ir::Diagnostic diag;
    switch (clang_getDiagnosticSeverity(d)) {
    case CXDiagnostic_Ignored:
      diag.severity = ir::Diagnostic::Severity::Ignored;
      break;
    case CXDiagnostic_Note:
      diag.severity = ir::Diagnostic::Severity::Note;
      break;
    case CXDiagnostic_Warning:
      diag.severity = ir::Diagnostic::Severity::Warning;
      break;
    case CXDiagnostic_Error:
      diag.severity = ir::Diagnostic::Severity::Error;
      break;
    case CXDiagnostic_Fatal:
      diag.severity = ir::Diagnostic::Severity::Fatal;
      break;
    }
    diag.message = cxstr(clang_formatDiagnostic(d, clang_defaultDiagnosticDisplayOptions()));
    diag.loc = locOfLocation(clang_getDiagnosticLocation(d));
    if (diag.severity == ir::Diagnostic::Severity::Error ||
        diag.severity == ir::Diagnostic::Severity::Fatal) {
      const bool fatal = diag.severity == ir::Diagnostic::Severity::Fatal;
      res.errors.push_back({fatal ? "fatal" : "error", diag.loc.file,
                            static_cast<int>(diag.loc.line), static_cast<int>(diag.loc.col),
                            cxstr(clang_getDiagnosticSpelling(d))});
    }
    clang_disposeDiagnostic(d);
    res.tu.diagnostics.push_back(std::move(diag));
  }

  res.status = core::TuStatus::Complete;
  for (const core::TuDiagnostic& error : res.errors) {
    if (error.severity == "fatal")
      res.status = core::TuStatus::Failed;
    else if (res.status == core::TuStatus::Complete)
      res.status = core::TuStatus::Partial;
  }
  res.files.push_back(path);
  clang_getInclusions(
      tu,
      +[](CXFile file, CXSourceLocation*, unsigned, CXClientData data) {
        static_cast<std::vector<std::string>*>(data)->push_back(cxstr(clang_getFileName(file)));
      },
      &res.files);

  clang_disposeTranslationUnit(tu);
  clang_disposeIndex(index);

  res.ok = true;
  return res;
}

} // namespace kagami::frontend