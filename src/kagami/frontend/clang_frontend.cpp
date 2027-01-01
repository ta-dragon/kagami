#include "frontend/clang_frontend.h"

#include "core/deep_stack.h"
#include "core/path.h"
#include "ir/ir_dump.h" // walkPreorder
#include "midend/cfg.h" // inferNoReturn

#include <clang-c/Index.h>

#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>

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
// Type hashing
// ---------------------------------------------------------------------------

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

/// Canonical facts for a type (T-74): kind, signedness, pointer-ness.
void setCanonicalInfo(ir::Type& type, CXType canon) {
  type.canonicalKind = mapTypeKind(canon.kind);
  type.isPointer = canon.kind == CXType_Pointer || canon.kind == CXType_BlockPointer;
  type.isPod = clang_isPODType(canon) != 0;
  type.isUnion = canon.kind == CXType_Record &&
                 clang_getCursorKind(clang_getTypeDeclaration(canon)) == CXCursor_UnionDecl;
  CXType value = canon;
  if (canon.kind == CXType_Enum)
    value = clang_getCanonicalType(clang_getEnumDeclIntegerType(clang_getTypeDeclaration(canon)));
  switch (value.kind) {
  case CXType_Char_S:
  case CXType_SChar:
  case CXType_Short:
  case CXType_Int:
  case CXType_Long:
  case CXType_LongLong:
  case CXType_Int128:
  case CXType_Float:
  case CXType_Double:
  case CXType_LongDouble:
    type.isSigned = true;
    break;
  case CXType_WChar: // 16-bit (MSVC) wchar_t is unsigned; 32-bit is signed
    type.isSigned = clang_Type_getSizeOf(value) > 2;
    break;
  default:
    break;
  }
}

/// A class with a virtual method, directly or in a base: typeid evaluates it.
bool isPolymorphic(CXType t, int depth = 0) {
  CXCursor decl = clang_getTypeDeclaration(clang_getCanonicalType(t));
  CXCursor def = clang_getCursorDefinition(decl);
  if (clang_Cursor_isNull(def) || depth > 16)
    return false;
  struct Ctx {
    bool found;
    int depth;
  } ctx{false, depth};
  clang_visitChildren(
      def,
      +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
        auto& c = *static_cast<Ctx*>(data);
        CXCursorKind k = clang_getCursorKind(child);
        if (((k == CXCursor_CXXMethod || k == CXCursor_Destructor) &&
             clang_CXXMethod_isVirtual(child)) ||
            (k == CXCursor_CXXBaseSpecifier &&
             isPolymorphic(clang_getCursorType(child), c.depth + 1)))
          c.found = true;
        return c.found ? CXChildVisit_Break : CXChildVisit_Continue;
      },
      &ctx);
  return ctx.found;
}

bool endsWith(const std::string& s, const std::string& tail) {
  return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

/// [[noreturn]], _Noreturn, __attribute__((noreturn)), __declspec(noreturn)
/// on this declaration (docs/impl/0001, "noreturn").
bool declaredNoReturn(CXCursor decl) {
  // GNU and declspec forms become part of the function type.
  const CXType type = clang_getCursorType(decl);
  if (endsWith(cxstr(clang_getTypeSpelling(type)), "__attribute__((noreturn))") &&
      cxstr(clang_getTypeSpelling(clang_getResultType(type))).find("noreturn") == std::string::npos)
    return true;
  // The keyword and [[...]] forms are only visible as attributes. Their tokens
  // are empty under macros, and function templates print without them, so both
  // the token and the pretty-printed declaration are read.
  struct Attrs {
    bool any = false;
    bool noreturn = false;
  } attrs;
  clang_visitChildren(
      decl,
      +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
        // Attributes with a cursor kind of their own (dllimport, ...) are others.
        if (clang_getCursorKind(child) != CXCursor_UnexposedAttr)
          return CXChildVisit_Continue;
        auto& found = *static_cast<Attrs*>(data);
        found.any = true;
        // Only the word the attribute starts with. Under macros the extent can
        // run from the macro definition to its use, over most of a header. Read
        // from the buffer: windows.h has some 26,000 attributes, and
        // clang_getLocationForOffset searches the list of files each time.
        CXFile file = nullptr;
        unsigned offset = 0;
        clang_getFileLocation(clang_getRangeStart(clang_getCursorExtent(child)), &file, nullptr,
                              nullptr, &offset);
        size_t size = 0;
        const char* text =
            file ? clang_getFileContents(clang_Cursor_getTranslationUnit(child), file, &size)
                 : nullptr;
        if (!text || offset >= size)
          return CXChildVisit_Continue;
        const std::string_view rest(text + offset, size - offset);
        const std::string_view first = rest.substr(
            0, rest.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_"
                                      "0123456789"));
        found.noreturn = found.noreturn || first == "noreturn" || first == "_Noreturn";
        return CXChildVisit_Continue;
      },
      &attrs);
  if (!attrs.any || attrs.noreturn)
    return attrs.noreturn;
  CXPrintingPolicy policy = clang_getCursorPrintingPolicy(decl);
  clang_PrintingPolicy_setProperty(policy, CXPrintingPolicy_TerseOutput, 1);
  const std::string text = cxstr(clang_getCursorPrettyPrinted(decl, policy));
  clang_PrintingPolicy_dispose(policy);
  const std::string head = text.substr(0, text.find('{'));
  return head.find("_Noreturn ") != std::string::npos ||
         head.find("[[noreturn]]") != std::string::npos ||
         head.find("[[_Noreturn]]") != std::string::npos;
}

bool isFunctionCursor(CXCursorKind k) {
  return k == CXCursor_FunctionDecl || k == CXCursor_CXXMethod || k == CXCursor_FunctionTemplate;
}

// ---------------------------------------------------------------------------
// Function identity (R16). Built from semantic parents, so a member defined
// out of line is identified like one defined in its class, and from canonical
// types, so it does not depend on typedef or template parameter names.
// ---------------------------------------------------------------------------

std::string canonicalSpelling(CXType t) {
  return cxstr(clang_getTypeSpelling(clang_getCanonicalType(t)));
}

std::string functionIdentity(CXCursor c);

/// "ns::Class<int>::" for the declarations that semantically contain `c`.
std::string scopeOf(CXCursor c) {
  const CXCursor p = clang_getCursorSemanticParent(c);
  if (clang_Cursor_isNull(p))
    return "";
  const CXCursorKind kind = clang_getCursorKind(p);
  std::string name;
  switch (kind) {
  case CXCursor_TranslationUnit:
    return "";
  case CXCursor_ClassDecl:
  case CXCursor_StructDecl:
  case CXCursor_UnionDecl:
  case CXCursor_ClassTemplatePartialSpecialization:
    // A specialization's type carries its arguments and full qualification.
    if (kind == CXCursor_ClassTemplatePartialSpecialization ||
        !clang_Cursor_isNull(clang_getSpecializedCursorTemplate(p)))
      return canonicalSpelling(clang_getCursorType(p)) + "::";
    [[fallthrough]];
  case CXCursor_Namespace:
  case CXCursor_ClassTemplate:
    name = cxstr(clang_getCursorSpelling(p));
    return scopeOf(p) + (name.empty() ? "(anonymous)" : name) + "::";
  case CXCursor_FunctionDecl:
  case CXCursor_CXXMethod:
  case CXCursor_Constructor:
  case CXCursor_Destructor:
  case CXCursor_ConversionFunction:
  case CXCursor_FunctionTemplate:
    return functionIdentity(p) + "::"; // member of a local class
  default:
    return scopeOf(p); // extern "C" and the like
  }
}

/// "<class,int,>" of a function template.
std::string templateParameters(CXCursor c) {
  std::string out = "<";
  clang_visitChildren(
      c,
      +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
        auto& text = *static_cast<std::string*>(data);
        switch (clang_getCursorKind(child)) {
        case CXCursor_TemplateTypeParameter:
          text += "class,";
          break;
        case CXCursor_NonTypeTemplateParameter:
          text += canonicalSpelling(clang_getCursorType(child)) + ",";
          break;
        case CXCursor_TemplateTemplateParameter:
          text += "template,";
          break;
        default:
          break;
        }
        return CXChildVisit_Continue;
      },
      &out);
  return out + ">";
}

/// Arguments of a function template specialization ("" for anything else).
std::string specializationArguments(CXCursor c) {
  const int n = clang_Cursor_getNumTemplateArguments(c);
  if (n < 0)
    return "";
  std::string out = "<";
  for (unsigned i = 0; i < static_cast<unsigned>(n); ++i) {
    switch (clang_Cursor_getTemplateArgumentKind(c, i)) {
    case CXTemplateArgumentKind_Type:
      out += canonicalSpelling(clang_Cursor_getTemplateArgumentType(c, i));
      break;
    case CXTemplateArgumentKind_Integral:
      out += std::to_string(clang_Cursor_getTemplateArgumentValue(c, i));
      break;
    default: { // packs, templates, declarations: only the USR names them
      const std::string usr = cxstr(clang_getCursorUSR(c));
      out += usr.substr(std::min(usr.find('@'), usr.size())); // no file name
      break;
    }
    }
    out += ",";
  }
  return out + ">";
}

std::string functionIdentity(CXCursor c) {
  std::string out = scopeOf(c) + cxstr(clang_getCursorSpelling(c));
  if (clang_getCursorKind(c) == CXCursor_FunctionTemplate)
    out += templateParameters(c);
  out += specializationArguments(c);
  // The canonical function type lists the parameter types (without their
  // top-level const) and the const/ref qualifiers of a method.
  return out + "|" + canonicalSpelling(clang_getCursorType(c));
}

bool isExprOrStmt(CXCursorKind k) { return clang_isExpression(k) || clang_isStatement(k); }

/// Identity of an expression/statement cursor: the underlying Stmt pointer
/// (data[0], the parent decl, differs between ways of reaching the cursor).
struct StmtKey {
  const void* stmt;
  int kind;
  bool operator==(const StmtKey& o) const { return stmt == o.stmt && kind == o.kind; }
};
struct StmtKeyHash {
  size_t operator()(const StmtKey& k) const {
    return std::hash<const void*>{}(k.stmt) ^ static_cast<size_t>(k.kind);
  }
};
StmtKey stmtKey(CXCursor c) { return {c.data[1], static_cast<int>(c.kind)}; }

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
    // Where the code is used: the expansion site for a macro body, the written
    // position for a macro argument. Never a #line-presumed name.
    clang_getFileLocation(loc, &file, &line, &col, &offset);
    if (file)
      out.file = cxstr(clang_getFileName(file));
  }
  out.line = line;
  out.col = col;
  out.offset = offset;
  return out;
}

bool isFunctionKind(CXCursorKind k) {
  return k == CXCursor_FunctionDecl || k == CXCursor_CXXMethod || k == CXCursor_Constructor ||
         k == CXCursor_Destructor || k == CXCursor_ConversionFunction ||
         k == CXCursor_FunctionTemplate;
}

bool inSystemHeader(CXCursor c) {
  return clang_Location_isInSystemHeader(clang_getCursorLocation(c)) != 0;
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
    // References are resolved once every declaration has a node, so forward
    // references need no on-demand lowering.
    for (ir::Node* ref : refs_) {
      auto it = declNodes_.find(ref->declId);
      if (it != declNodes_.end())
        ref->refId = it->second->id;
    }
    // Any redeclaration may carry noreturn, so flags are applied last.
    for (ir::Node* f : functions_)
      f->isNoReturn = noReturn_.count(f->declId) != 0;
    for (ir::Node* ref : refs_)
      ref->isNoReturn = noReturn_.count(ref->declId) != 0;
    return n;
  }

  /// Count expression/statement cursors that lowering never visited.
  unsigned countDropped(CXCursor tuCursor) {
    struct Ctx {
      Lowering* self;
      unsigned dropped;
    } ctx{this, 0};
    clang_visitChildren(
        tuCursor,
        +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
          auto& c = *static_cast<Ctx*>(data);
          CXCursorKind k = clang_getCursorKind(child);
          // Declarations that hold no runtime code.
          if (isSkippedChild(k) || k == CXCursor_ParmDecl || k == CXCursor_FieldDecl ||
              k == CXCursor_EnumConstantDecl || k == CXCursor_TypedefDecl ||
              k == CXCursor_TypeAliasTemplateDecl || clang_isAttribute(k))
            return CXChildVisit_Continue;
          if (c.self->skipSystemBodies && isFunctionKind(k) && inSystemHeader(child))
            return CXChildVisit_Continue; // body deliberately not lowered
          if (c.self->skipped_.count(stmtKey(child)))
            return CXChildVisit_Continue;
          if (isExprOrStmt(k) && !c.self->lowered_.count(stmtKey(child))) {
            if (kagamiTrace()) {
              ir::SourceLocation l = c.self->locOf(child);
              trace("[dropped] kind=%d %s\n", static_cast<int>(k), l.str().c_str());
            }
            ++c.dropped;
          }
          return CXChildVisit_Recurse;
        },
        &ctx);
    return ctx.dropped;
  }

  std::map<std::string, unsigned> unhandled;
  std::map<std::tuple<std::string, unsigned, unsigned>, ir::SourceLocation> macroSpellings;
  bool skipSystemBodies = false;
  bool linkage = false; ///< fill symbols and fieldNames
  std::map<int, ir::Symbol> symbols;
  std::map<int, std::string> fieldNames;
  int declCount() const { return static_cast<int>(declIds_.size()); }
  /// T-99: where code was nested too deeply to be read, once per function.
  std::vector<ir::SourceLocation> tooDeep;
  int deepest = 0;

 private:
  ir::Arena& arena_;
  CXTranslationUnit tu_;
  std::unordered_set<uint32_t>* cov_;            ///< Fuzz coverage sink (may be null)
  std::unordered_map<int, ir::Node*> declNodes_; ///< declId → node (definition wins)
  std::unordered_map<const void*, int> declIds_; ///< canonical Decl* → declId
  std::string identity_;                         ///< of the function being lowered
  std::vector<ir::Node*> refs_;                  ///< DeclRef/MemberRef awaiting refId
  std::vector<ir::Node*> functions_;             ///< Function nodes (noreturn pass)
  std::unordered_set<int> noReturn_;             ///< declIds declared noreturn
  std::unordered_set<StmtKey, StmtKeyHash> lowered_;
  std::unordered_set<StmtKey, StmtKeyHash> skipped_; ///< compiler-synthesized subtrees
  std::unordered_map<CXType, ir::Type*, TypeHash, TypeEq> typeMemo_;
  int depth_ = 0;
  bool cut_ = false; ///< the function being lowered is already in tooDeep

  int declIdOf(CXCursor decl) {
    if (clang_Cursor_isNull(decl) || !clang_isDeclaration(clang_getCursorKind(decl)))
      return -1;
    CXCursor canon = clang_getCanonicalCursor(decl);
    const auto [it, added] = declIds_.emplace(canon.data[0], static_cast<int>(declIds_.size()));
    if (added && linkage)
      noteSymbol(canon, it->second);
    return it->second;
  }

  /// T-89: the names other units know `decl` by.
  void noteSymbol(CXCursor decl, int declId) {
    const CXCursorKind kind = clang_getCursorKind(decl);
    if (kind == CXCursor_FieldDecl) {
      const CXType record = clang_getCursorType(clang_getCursorSemanticParent(decl));
      fieldNames[declId] =
          stripTagPrefix(canonicalSpelling(record)) + "." + cxstr(clang_getCursorSpelling(decl));
      return;
    }
    if (kind != CXCursor_FunctionDecl && kind != CXCursor_CXXMethod &&
        kind != CXCursor_Constructor && kind != CXCursor_Destructor &&
        kind != CXCursor_ConversionFunction && kind != CXCursor_VarDecl)
      return;
    const CXLinkageKind link = clang_getCursorLinkage(decl);
    if (link == CXLinkage_NoLinkage || link == CXLinkage_Invalid || inSystemHeader(decl))
      return;
    // Inside a template nothing has a name of its own yet, and asking for one
    // is not safe.
    for (CXCursor p = clang_getCursorSemanticParent(decl);
         !clang_Cursor_isNull(p) && !clang_isTranslationUnit(clang_getCursorKind(p));
         p = clang_getCursorSemanticParent(p)) {
      const CXCursorKind k = clang_getCursorKind(p);
      if (k == CXCursor_ClassTemplate || k == CXCursor_ClassTemplatePartialSpecialization ||
          k == CXCursor_FunctionTemplate)
        return;
    }
    ir::Symbol symbol;
    symbol.name = cxstr(clang_Cursor_getMangling(decl));
    if (symbol.name.empty())
      return;
    symbol.signature = canonicalSpelling(clang_getCursorType(decl));
    symbol.external = link == CXLinkage_External;
    symbols.emplace(declId, std::move(symbol));
  }

  /// Record a referenced function (or the template it instantiates) as noreturn.
  void noteNoReturn(CXCursor decl, int declId) {
    if (declId < 0 || noReturn_.count(declId) || !isFunctionCursor(clang_getCursorKind(decl)))
      return;
    const CXCursor pattern = clang_getSpecializedCursorTemplate(decl);
    if (declaredNoReturn(decl) || (!clang_Cursor_isNull(pattern) && declaredNoReturn(pattern)))
      noReturn_.insert(declId);
  }

  void declare(CXCursor c, ir::Node* n) {
    n->declId = declIdOf(c);
    if (n->declId < 0)
      return;
    if (clang_isCursorDefinition(c))
      declNodes_[n->declId] = n;
    else
      declNodes_.emplace(n->declId, n);
  }

  // --- helpers -------------------------------------------------------------

  void cov(int ns, int kind) {
    if (cov_)
      cov_->insert((static_cast<uint32_t>(ns) << 24) | static_cast<uint32_t>(kind));
  }

  ir::SourceLocation locOf(CXCursor c) { return locOfLocation(clang_getCursorLocation(c)); }

  ir::Node* mk(ir::Node::Kind k, CXCursor c) {
    cov(3, static_cast<int>(k));
    auto* n = arena_.makeNode(k, locOf(c));
    if (k == ir::Node::Kind::Function || clang_isDeclaration(clang_getCursorKind(c)))
      n->isSystemHeader = inSystemHeader(c);
    if (k == ir::Node::Kind::Function)
      n->endOffset = locOfLocation(clang_getRangeEnd(clang_getCursorExtent(c))).offset;
    noteMacroSpelling(c, n->loc);
    return n;
  }

  void noteMacroSpelling(CXCursor c, const ir::SourceLocation& at) {
    CXFile file = nullptr;
    unsigned line = 0, col = 0;
    clang_getSpellingLocation(clang_getCursorLocation(c), &file, &line, &col, nullptr);
    if (!file) // built-in or token-pasting scratch buffer
      return;
    ir::SourceLocation spelled{cxstr(clang_getFileName(file)), line, col, 0};
    if (spelled.line != at.line || spelled.file != at.file)
      macroSpellings.emplace(std::make_tuple(at.file, at.line, at.col), std::move(spelled));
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

  std::vector<std::string> tokensOf(CXCursor c) {
    CXSourceRange r = clang_getCursorExtent(c);
    CXToken* tokens = nullptr;
    unsigned n = 0;
    clang_tokenize(tu_, r, &tokens, &n);
    std::vector<std::string> out;
    out.reserve(n);
    for (unsigned i = 0; i < n; ++i)
      out.push_back(cxstr(clang_getTokenSpelling(tu_, tokens[i])));
    if (tokens)
      clang_disposeTokens(tu_, tokens, n);
    return out;
  }

  std::string tokenText(CXCursor c) {
    std::string out;
    for (const std::string& t : tokensOf(c))
      out += t;
    return out;
  }

  // --- literals ------------------------------------------------------------

  /// Value of a literal (or constant expression) as clang evaluates it. The
  /// tokens of the extent are no use for literals that come from macros.
  static void evaluate(CXCursor c, ir::Node* n) {
    CXEvalResult result = clang_Cursor_Evaluate(c);
    if (!result)
      return;
    const CXEvalResultKind kind = clang_EvalResult_getKind(result);
    if (kind == CXEval_Int && (!n->type || n->type->bitWidth <= 64)) {
      n->intValue = clang_EvalResult_isUnsignedInt(result)
                        ? static_cast<long long>(clang_EvalResult_getAsUnsigned(result))
                        : clang_EvalResult_getAsLongLong(result);
    } else if (kind == CXEval_Float) {
      n->floatValue = clang_EvalResult_getAsDouble(result);
    }
    clang_EvalResult_dispose(result);
  }

  /// The single token spelling a literal, read where it is written (the macro
  /// definition for a macro body). Empty for scratch and built-in buffers.
  std::string spelledToken(CXCursor c) {
    CXFile file = nullptr;
    unsigned offset = 0;
    clang_getSpellingLocation(clang_getCursorLocation(c), &file, nullptr, nullptr, &offset);
    if (!file)
      return "";
    // The one-character range at the spelling yields the token starting there.
    // (clang_getToken returns nothing for some macro arguments.)
    CXToken* tokens = nullptr;
    unsigned count = 0;
    clang_tokenize(tu_,
                   clang_getRange(clang_getLocationForOffset(tu_, file, offset),
                                  clang_getLocationForOffset(tu_, file, offset + 1)),
                   &tokens, &count);
    std::string out;
    if (count > 0) {
      const CXTokenKind kind = clang_getTokenKind(tokens[0]);
      if (kind == CXToken_Literal || kind == CXToken_Keyword) // keyword: true/false
        out = cxstr(clang_getTokenSpelling(tu_, tokens[0]));
    }
    if (tokens)
      clang_disposeTokens(tu_, tokens, count);
    return out;
  }

  /// A string literal may be several tokens ("a" "b").
  std::string stringText(CXCursor c) {
    CXFile spelled = nullptr, used = nullptr;
    unsigned spelledAt = 0, usedAt = 0;
    const CXSourceLocation loc = clang_getCursorLocation(c);
    clang_getSpellingLocation(loc, &spelled, nullptr, nullptr, &spelledAt);
    clang_getFileLocation(loc, &used, nullptr, nullptr, &usedAt);
    if (!spelled) // __FILE__, __DATE__, #x
      return "";
    if (used && clang_File_isEqual(spelled, used) && spelledAt == usedAt)
      return tokenText(c);
    return cxstr(clang_getCursorSpelling(c)); // macro body: clang prints it
  }

  ir::Node* lowerLiteral(ir::Node::Kind k, CXCursor c) {
    auto* n = mk(k, c);
    n->type = lowerType(clang_getCursorType(c));
    n->stringValue = spelledToken(c);
    evaluate(c, n);
    // Only __LINE__ (or a paste that happens to match) has no token and a
    // value at or just after the line it is used on.
    n->isLineNumber = k == ir::Node::Kind::IntegerLiteral && n->stringValue.empty() &&
                      n->intValue && *n->intValue >= n->loc.line &&
                      *n->intValue <= n->loc.line + 16LL;
    return n;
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
    // Parts written by a macro all start where it is used: nothing to tell.
    if (roles.size() == 2 && (roles == "ii" || roles == "cc" || roles == "nn"))
      return {};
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

    // Inside its namespace, or after `using`, a class is written without it.
    if (const CXType canon = clang_getCanonicalType(t);
        !type->base && canon.kind == CXType_Record && !clang_equalTypes(t, canon) &&
        cxstr(clang_getTypeSpelling(canon)) != type->spelling)
      type->base = lowerType(canon);

    if (type->kind == ir::Type::Kind::Record || type->kind == ir::Type::Kind::Enum) {
      type->name = stripTagPrefix(type->spelling);
    } else if (type->kind == ir::Type::Kind::Typedef) {
      type->name = type->spelling;
    }

    setCanonicalInfo(*type, clang_getCanonicalType(t));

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
        // The alignment of an array of an incomplete record crashes libclang.
        long long al = sz > 0 ? clang_Type_getAlignOf(t) : 0;
        if (sz > 0)
          type->sizeBytes = static_cast<unsigned>(sz);
        if (al > 0)
          type->alignBytes = static_cast<unsigned>(al);
        type->bitWidth = type->sizeBytes * 8;
      }
    }
    return type;
  }

  // --- children ------------------------------------------------------------

  void lowerChildren(ir::Node* n, CXCursor c) { lowerChildList(n, childrenOf(c)); }

  void lowerChildList(ir::Node* n, const std::vector<CXCursor>& kids) {
    for (CXCursor child : kids) {
      if (isSkippedChild(clang_getCursorKind(child)))
        continue;
      if (auto* kid = lowerCursor(child))
        n->kids.push_back(kid);
    }
  }

  static void markUnevaluated(ir::Node* n) {
    for (ir::Node* k : ir::walkPreorder(n))
      k->isUnevaluated = true;
  }

  void lowerUnevaluated(ir::Node* n, CXCursor child) {
    if (isSkippedChild(clang_getCursorKind(child)))
      return;
    if (auto* kid = lowerCursor(child)) {
      markUnevaluated(kid);
      n->unevaluatedKids.push_back(kid);
    }
  }

  /// First expression child of a cursor, or the null cursor.
  CXCursor firstExpr(const std::vector<CXCursor>& kids) {
    for (CXCursor child : kids) {
      if (clang_isExpression(clang_getCursorKind(child)))
        return child;
    }
    return clang_getNullCursor();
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

  /// Function kids: ParmVar..., MemberInit/base initializer..., Compound.
  ir::Node* lowerFunction(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Function, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    setFunctionRole(n, c);
    n->isVirtual = clang_CXXMethod_isVirtual(c) != 0;
    declare(c, n);
    functions_.push_back(n);
    if (declaredNoReturn(c))
      noReturn_.insert(n->declId);
    const bool ctor = clang_getCursorKind(c) == CXCursor_Constructor ||
                      clang_getTemplateCursorKind(c) == CXCursor_Constructor;
    std::string member; // set by the MemberRef preceding a member initializer
    int field = -1;
    const bool declarationOnly = skipSystemBodies && inSystemHeader(c);
    if (!declarationOnly)
      n->identity = functionIdentity(c);
    const std::string outer = std::exchange(identity_, n->identity);
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (declarationOnly && ck != CXCursor_ParmDecl)
        continue;
      if (ck == CXCursor_ParmDecl || ck == CXCursor_CompoundStmt) {
        if (auto* kid = lowerCursor(child))
          n->kids.push_back(kid);
      } else if (ck == CXCursor_MemberRef) {
        member = cxstr(clang_getCursorSpelling(child));
        const CXCursor target = clang_getCursorReferenced(child);
        field = clang_getCursorKind(target) == CXCursor_FieldDecl ? declIdOf(target) : -1;
      } else if (clang_isStatement(ck)) {
        // Function-try-block: keep the "body is a Compound" shape.
        auto* body = mk(ir::Node::Kind::Compound, child);
        if (auto* kid = lowerCursor(child))
          body->kids.push_back(kid);
        n->kids.push_back(body);
      } else if (clang_isExpression(ck)) {
        if (ctor && !member.empty()) {
          auto* init = mk(ir::Node::Kind::MemberInit, child);
          init->name = member;
          init->declId = field;
          lowerChildList(init, {child});
          n->kids.push_back(init);
        } else if (ctor && (ck == CXCursor_CallExpr || ck == CXCursor_UnexposedExpr)) {
          lowerChildList(n, {child}); // base-class / delegating initializer
        } else {
          lowerUnevaluated(n, child); // noexcept(...) and similar
        }
        member.clear();
      }
    }
    identity_ = outer;
    return n;
  }

  ir::Node* lowerRecord(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Record, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    declare(c, n);
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (clang_isExpression(ck))
        lowerUnevaluated(n, child); // arguments of a specialization
      if (isSkippedChild(ck) || !clang_isDeclaration(ck))
        continue;
      if (auto* kid = lowerCursor(child)) {
        const bool local = !identity_.empty() && kid->kind == ir::Node::Kind::Function;
        (local ? n->localMethods : n->kids).push_back(kid);
      }
    }
    return n;
  }

  /// Var kids: the initializer (plus the size expression of a VLA). Constant
  /// array bounds and decltype operands go to unevaluatedKids.
  void lowerVarChildren(ir::Node* n, CXCursor c) {
    std::vector<CXCursor> kids = childrenOf(c);
    const bool hasInit = !clang_Cursor_isNull(clang_Cursor_getVarDeclInitializer(c));
    const bool vla = clang_getCanonicalType(clang_getCursorType(c)).kind == CXType_VariableArray;
    size_t init = kids.size();
    for (size_t i = 0; hasInit && i < kids.size(); ++i) {
      if (clang_isExpression(clang_getCursorKind(kids[i])))
        init = i; // the initializer is the last expression child
    }
    for (size_t i = 0; i < kids.size(); ++i) {
      if (!clang_isExpression(clang_getCursorKind(kids[i])) || i == init || vla)
        lowerChildList(n, {kids[i]});
      else
        lowerUnevaluated(n, kids[i]);
    }
  }

  /// A variable the language itself initializes (range-for, catch).
  ir::Node* lowerImplicitVar(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Var, c);
    n->name = cxstr(clang_getCursorSpelling(c));
    n->type = lowerType(clang_getCursorType(c));
    n->isImplicit = true;
    declare(c, n);
    auto* init = mk(ir::Node::Kind::ImplicitValueInit, c);
    init->type = n->type;
    init->isImplicit = true;
    n->kids.push_back(init);
    for (CXCursor child : childrenOf(c)) {
      if (isExprOrStmt(clang_getCursorKind(child)))
        skipped_.insert(stmtKey(child)); // synthesized `*__begin1`
    }
    return n;
  }

  // --- expressions with their own node kinds ---------------------------------

  ir::Node* lowerNew(CXCursor c) {
    auto* n = mk(ir::Node::Kind::New, c);
    n->type = lowerType(clang_getCursorType(c));
    const auto kids = childrenOf(c);
    const auto toks = tokensOf(c);
    size_t i = 0;
    while (i < toks.size() && toks[i] != "new")
      ++i;
    ++i;
    if (i < toks.size() && toks[i] == "(") {
      // Placement syntax. A pointer argument means the caller supplies the
      // storage; `new (std::nothrow) T` still allocates.
      CXCursor arg = firstExpr(kids);
      if (!clang_Cursor_isNull(arg))
        n->isPlacement = clang_getCanonicalType(clang_getCursorType(arg)).kind == CXType_Pointer;
      for (int depth = 0; i < toks.size(); ++i) {
        depth += toks[i] == "(" ? 1 : toks[i] == ")" ? -1 : 0;
        if (depth == 0)
          break;
      }
      ++i;
    }
    for (int depth = 0; i < toks.size(); ++i) {
      if (toks[i] == "[" && depth == 0) {
        n->isArrayForm = true;
        break;
      }
      if (toks[i] == "{" || toks[i] == "(" && depth == 0 && i > 0 && toks[i - 1] != "new")
        break;
      depth += toks[i] == "<" ? 1 : toks[i] == ">" ? -1 : 0;
    }
    lowerChildList(n, kids);
    return n;
  }

  /// `[...]` introducer → default by-reference flag and explicit `&x` names.
  void parseCaptures(const std::vector<std::string>& toks, bool& defaultRef,
                     std::unordered_set<std::string>& refNames) {
    if (toks.empty() || toks[0] != "[")
      return;
    int depth = 0;
    for (size_t i = 0; i < toks.size(); ++i) {
      const std::string& t = toks[i];
      if (t == "[" || t == "(" || t == "{") {
        ++depth;
      } else if (t == "]" || t == ")" || t == "}") {
        if (--depth == 0)
          break;
      } else if (depth == 1 && t == "&" && (toks[i - 1] == "[" || toks[i - 1] == ",") &&
                 i + 1 < toks.size()) {
        if (toks[i + 1] == "," || toks[i + 1] == "]")
          defaultRef = true;
        else
          refNames.insert(toks[i + 1]);
      }
    }
  }

  ir::Node* lowerLambda(CXCursor c) {
    auto* n = mk(ir::Node::Kind::Lambda, c);
    n->type = lowerType(clang_getCursorType(c));
    auto* fn = mk(ir::Node::Kind::Function, c);
    fn->name = "lambda@" + std::to_string(fn->loc.line) + ":" + std::to_string(fn->loc.col);
    fn->declId = static_cast<int>(declIds_.size());
    declIds_.emplace(fn, fn->declId);
    n->lambdaFn = fn;
    // Lambdas are identified through the enclosing function.
    fn->identity = identity_ + "::(lambda)";
    const std::string outer = std::exchange(identity_, fn->identity);

    bool defaultRef = false;
    std::unordered_set<std::string> refNames;
    parseCaptures(tokensOf(c), defaultRef, refNames);

    std::vector<std::pair<std::string, CXCursor>> explicitRefs;
    for (CXCursor child : childrenOf(c)) {
      CXCursorKind ck = clang_getCursorKind(child);
      if (ck == CXCursor_ParmDecl || ck == CXCursor_CompoundStmt) {
        if (auto* kid = lowerCursor(child))
          fn->kids.push_back(kid);
      } else if (ck == CXCursor_VariableRef) {
        const std::string name = cxstr(clang_getCursorSpelling(child));
        if (refNames.count(name))
          explicitRefs.emplace_back(name, child);
      } else if (clang_isExpression(ck)) {
        lowerChildList(n, {child}); // by-value copy / init-capture operands
      }
    }
    for (auto& [name, ref] : explicitRefs)
      addRefCapture(n, name, clang_getCursorReferenced(ref), ref);
    if (defaultRef)
      collectImplicitRefCaptures(n, c);
    identity_ = outer;
    return n;
  }

  void addRefCapture(ir::Node* lambda, const std::string& name, CXCursor decl, CXCursor at) {
    const int id = declIdOf(decl);
    for (const ir::Node* r : lambda->refCaptures) {
      if (r->declId == id)
        return;
    }
    auto* ref = mk(ir::Node::Kind::DeclRef, at);
    ref->name = name;
    ref->type = lowerType(clang_getCursorType(decl));
    ref->declId = id;
    ref->isImplicit = true;
    refs_.push_back(ref);
    lambda->refCaptures.push_back(ref);
  }

  /// `[&]`: every enclosing local the body names is captured by reference.
  void collectImplicitRefCaptures(ir::Node* n, CXCursor c) {
    struct Ctx {
      Lowering* self;
      ir::Node* lambda;
      unsigned begin, end;
    } ctx{this, n, 0, 0};
    CXSourceRange ext = clang_getCursorExtent(c);
    ctx.begin = locOfLocation(clang_getRangeStart(ext)).offset;
    ctx.end = locOfLocation(clang_getRangeEnd(ext)).offset;
    clang_visitChildren(
        c,
        +[](CXCursor child, CXCursor, CXClientData data) -> CXChildVisitResult {
          auto& x = *static_cast<Ctx*>(data);
          if (clang_getCursorKind(child) != CXCursor_DeclRefExpr)
            return CXChildVisit_Recurse;
          CXCursor d = clang_getCursorReferenced(child);
          CXCursorKind dk = clang_getCursorKind(d);
          if ((dk == CXCursor_VarDecl || dk == CXCursor_ParmDecl) &&
              clang_getCursorLinkage(d) == CXLinkage_NoLinkage) {
            const unsigned at = locOfLocation(clang_getCursorLocation(d)).offset;
            if (at < x.begin || at > x.end) // declared outside the lambda
              x.self->addRefCapture(x.lambda, cxstr(clang_getCursorSpelling(child)), d, child);
          }
          return CXChildVisit_Continue;
        },
        &ctx);
  }

  // --- cursor dispatch -----------------------------------------------------

  /// Everything after lowering recurses over the IR, so it gets no deeper
  /// than this; what lies below is left out and reported.
  ir::Node* lowerCursor(CXCursor c) {
    if (depth_ >= kMaxNesting)
      return cutOff(c);
    const bool function = isFunctionKind(clang_getCursorKind(c));
    const bool cut = cut_;
    if (function || depth_ == 0)
      cut_ = false;
    deepest = std::max(deepest, ++depth_);
    ir::Node* n = lowerKind(c);
    --depth_;
    cut_ = function ? cut : cut_;
    return n;
  }

  ir::Node* cutOff(CXCursor c) {
    if (isExprOrStmt(clang_getCursorKind(c)))
      skipped_.insert(stmtKey(c));
    if (!cut_)
      tooDeep.push_back(locOf(c));
    cut_ = true;
    auto* n = mk(ir::Node::Kind::Unexposed, c);
    n->name = "TooDeep";
    return n;
  }

  ir::Node* lowerKind(CXCursor c) {
    using K = ir::Node::Kind;
    const CXCursorKind kind = clang_getCursorKind(c);
    cov(1, kind);
    trace("[lower] kind=%d name=%s\n", static_cast<int>(kind),
          kagamiTrace() ? cxstr(clang_getCursorSpelling(c)).c_str() : "");
    if (isExprOrStmt(kind))
      lowered_.insert(stmtKey(c));
    switch (kind) {
    case CXCursor_FunctionDecl:
    case CXCursor_CXXMethod:
    case CXCursor_Constructor:
    case CXCursor_Destructor:
    case CXCursor_ConversionFunction:
      return lowerFunction(c);
    case CXCursor_FunctionTemplate:
      return lowerFunction(c);
    case CXCursor_ParmDecl: {
      auto* n = mk(K::ParmVar, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declare(c, n);
      return n;
    }
    case CXCursor_VarDecl: {
      auto* n = mk(K::Var, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declare(c, n);
      const CX_StorageClass storage = clang_Cursor_getStorageClass(c);
      n->hasStaticStorage = storage == CX_SC_Static || storage == CX_SC_Extern;
      const CXLinkageKind linkage = clang_getCursorLinkage(c);
      n->isInternal = linkage == CXLinkage_Internal || linkage == CXLinkage_UniqueExternal ||
                      (storage == CX_SC_Static && linkage == CXLinkage_NoLinkage);
      lowerVarChildren(n, c);
      return n;
    }
    case CXCursor_FieldDecl: {
      auto* n = mk(K::Field, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declare(c, n);
      return n;
    }
    case CXCursor_StructDecl:
    case CXCursor_UnionDecl:
    case CXCursor_ClassDecl:
      return lowerRecord(c);
    case CXCursor_ClassTemplate:
      return lowerRecord(c);
    case CXCursor_EnumDecl: {
      auto* n = mk(K::Enum, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declare(c, n);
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
      declare(c, n);
      return n;
    }
    case CXCursor_TypedefDecl: {
      auto* n = mk(K::Typedef, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      n->type = lowerType(clang_getCursorType(c));
      declare(c, n);
      return n;
    }
    case CXCursor_Namespace:
    case CXCursor_LinkageSpec: {
      auto* n = mk(kind == CXCursor_Namespace ? K::Namespace : K::LinkageSpec, c);
      n->name = cxstr(clang_getCursorSpelling(c));
      declare(c, n);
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
      K k = kind == CXCursor_IfStmt      ? K::If
            : kind == CXCursor_WhileStmt ? K::While
            : kind == CXCursor_DoStmt    ? K::DoWhile
            : kind == CXCursor_ForStmt   ? K::For
                                         : K::Switch;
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
          if (n->kids.empty() && clang_isExpression(clang_getCursorKind(child)))
            evaluate(child, n); // `case -1:`, `case 'a':`, `case RED:`
          n->kids.push_back(kid);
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
      auto* n = mk(kind == CXCursor_ReturnStmt  ? K::Return
                   : kind == CXCursor_BreakStmt ? K::Break
                                                : K::Continue,
                   c);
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
    case CXCursor_CXXTryStmt: {
      auto* n = mk(K::Try, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_CXXCatchStmt: {
      auto* n = mk(K::Catch, c);
      for (CXCursor child : childrenOf(c)) {
        if (clang_getCursorKind(child) == CXCursor_VarDecl)
          n->kids.push_back(lowerImplicitVar(child));
        else
          lowerChildList(n, {child});
      }
      return n;
    }
    case CXCursor_CXXForRangeStmt: {
      auto* n = mk(K::ForRange, c);
      for (CXCursor child : childrenOf(c)) {
        if (clang_getCursorKind(child) == CXCursor_VarDecl)
          n->kids.push_back(lowerImplicitVar(child));
        else
          lowerChildList(n, {child});
      }
      return n;
    }
    // --- expressions -----------------------------------------------------
    case CXCursor_BinaryOperator:
    case CXCursor_CompoundAssignOperator: {
      auto* n = mk(K::Binary, c);
      n->opSpelling =
          cxstr(clang_getBinaryOperatorKindSpelling(clang_getCursorBinaryOperatorKind(c)));
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_UnaryOperator: {
      auto* n = mk(K::Unary, c);
      n->opSpelling =
          cxstr(clang_getUnaryOperatorKindSpelling(clang_getCursorUnaryOperatorKind(c)));
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_ConditionalOperator: {
      auto* n = mk(K::Conditional, c);
      n->type = lowerType(clang_getCursorType(c));
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_UnaryExpr: {
      // sizeof / alignof / noexcept (libclang name for the trait exprs).
      auto* n = mk(K::SizeOf, c);
      const auto toks = tokensOf(c);
      n->opSpelling = toks.empty() ? "sizeof" : toks.front();
      n->type = lowerType(clang_getCursorType(c));
      if (n->opSpelling == "sizeof" || n->opSpelling == "_Alignof" || n->opSpelling == "alignof") {
        if (CXEvalResult result = clang_Cursor_Evaluate(c)) {
          if (clang_EvalResult_getKind(result) == CXEval_Int)
            n->sizeValue = clang_EvalResult_getAsLongLong(result);
          clang_EvalResult_dispose(result);
        }
      }
      for (CXCursor child : childrenOf(c))
        lowerUnevaluated(n, child);
      return n;
    }
    case CXCursor_CXXNewExpr:
      return lowerNew(c);
    case CXCursor_CXXDeleteExpr: {
      auto* n = mk(K::Delete, c);
      const auto toks = tokensOf(c);
      for (size_t i = 0; i + 1 < toks.size(); ++i) {
        if (toks[i] == "delete") {
          n->isArrayForm = toks[i + 1] == "[";
          break;
        }
      }
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_CXXThrowExpr: {
      auto* n = mk(K::Throw, c);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_LambdaExpr:
      return lowerLambda(c);
    case CXCursor_CXXNullPtrLiteralExpr:
    case CXCursor_GNUNullExpr: {
      auto* n = mk(K::NullLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      n->intValue = 0;
      return n;
    }
    case CXCursor_CallExpr: {
      auto* n = mk(K::Call, c);
      n->type = lowerType(clang_getCursorType(c));
      const CXCursor target = clang_getCursorReferenced(c);
      if (clang_getCursorKind(target) == CXCursor_Constructor)
        n->declId = declIdOf(target);
      lowerChildren(n, c);
      return n;
    }
    case CXCursor_MemberRefExpr: {
      auto* n = mk(K::MemberRef, c);
      n->type = lowerType(clang_getCursorType(c));
      CXCursor ref = clang_getCursorReferenced(c);
      if (clang_getCursorKind(ref) == CXCursor_FieldDecl) {
        n->name = cxstr(clang_getCursorSpelling(ref));
        const CXType record = clang_getCursorType(clang_getCursorSemanticParent(ref));
        // Error and dependent records have no layout.
        if (record.kind != CXType_Invalid && record.kind != CXType_Unexposed &&
            !clang_Cursor_isBitField(ref)) {
          const long long bits = clang_Cursor_getOffsetOfField(ref);
          if (bits >= 0)
            n->fieldOffset = bits / 8;
        }
        n->nonZeroOffset = clang_Cursor_getOffsetOfField(ref) > 0;
      } else if (clang_getCursorKind(ref) == CXCursor_CXXMethod) {
        n->method = cxstr(clang_getCursorSpelling(ref));
      }
      n->declId = declIdOf(ref);
      noteNoReturn(ref, n->declId);
      refs_.push_back(n);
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
      const CXCursor ref = clang_getCursorReferenced(c);
      n->declId = declIdOf(ref);
      noteNoReturn(ref, n->declId);
      refs_.push_back(n);
      for (CXCursor child : childrenOf(c))
        lowerUnevaluated(n, child); // explicit template arguments
      return n;
    }
    case CXCursor_IntegerLiteral:
      return lowerLiteral(K::IntegerLiteral, c);
    case CXCursor_FloatingLiteral:
      return lowerLiteral(K::FloatingLiteral, c);
    case CXCursor_CharacterLiteral:
      return lowerLiteral(K::CharacterLiteral, c);
    case CXCursor_CXXBoolLiteralExpr:
      return lowerLiteral(K::BoolLiteral, c);
    case CXCursor_StringLiteral: {
      auto* n = mk(K::StringLiteral, c);
      n->type = lowerType(clang_getCursorType(c));
      n->stringValue = stringText(c); // includes quotes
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
      n->name = cursorKindNameBuf(kind);
      const auto kids = childrenOf(c);
      // typeid(expr) evaluates its operand only for polymorphic classes.
      CXCursor operand = firstExpr(kids);
      const bool unevaluated = kind == CXCursor_RequiresExpr ||
                               (kind == CXCursor_CXXTypeidExpr && !clang_Cursor_isNull(operand) &&
                                !isPolymorphic(clang_getCursorType(operand)));
      // A single-child UnexposedExpr is a transparent implicit-cast wrapper.
      if (!(kind == CXCursor_UnexposedExpr && kids.size() == 1))
        ++unhandled[n->name];
      if (unevaluated) {
        for (CXCursor child : kids)
          lowerUnevaluated(n, child);
      } else if (kind == CXCursor_CompoundLiteralExpr) {
        // `(__typeof__(x->f) *){p}`: only the initializer runs.
        CXCursor init = clang_getNullCursor();
        for (CXCursor child : kids) {
          if (clang_isExpression(clang_getCursorKind(child)))
            init = child;
        }
        for (CXCursor child : kids) {
          if (clang_equalCursors(child, init))
            lowerChildList(n, {child});
          else if (clang_isExpression(clang_getCursorKind(child)))
            lowerUnevaluated(n, child);
          else
            lowerChildList(n, {child});
        }
      } else {
        lowerChildList(n, kids);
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

void prepareLibclang() {
  static std::once_flag once;
  std::call_once(once, [] {
#ifdef _WIN32
    _putenv_s("LIBCLANG_NOTHREADS", "1");
#else
    setenv("LIBCLANG_NOTHREADS", "1", 1);
#endif
  });
}

ParseResult ClangFrontend::parse(const std::string& path, const ParseOptions& opts) {
  prepareLibclang();
  ParseResult result;
  core::onDeepStack([&] { result = parseHere(path, opts); });
  return result;
}

ParseResult ClangFrontend::parseHere(const std::string& path, const ParseOptions& opts) {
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
  args.reserve(opts.clangArgs.size() + 8);
#ifdef KAGAMI_CLANG_RESOURCE_DIR
  // First, so that a -resource-dir of the caller still wins.
  args.push_back("-resource-dir=" KAGAMI_CLANG_RESOURCE_DIR);
#endif
  for (const auto& a : opts.clangArgs)
    args.push_back(a.c_str());
  // For MSVC targets before C++20 clang leaves the bodies of uninstantiated
  // templates unparsed; they would be missing from the analysis. Last, so that
  // a captured build option cannot turn it back on.
  args.push_back("-fno-delayed-template-parsing");
  // Nothing reads warnings, and some are quadratic in how deep an expression
  // is. Also last: a captured -Werror would make errors of them.
  args.push_back("-w");
  // Old C that other compilers accept with a warning. Clang makes these errors,
  // and an error would silence most checkers in the function (R08).
  for (const char* a :
       {"-Wno-error=implicit-function-declaration", "-Wno-error=implicit-int",
        "-Wno-error=int-conversion", "-Wno-error=incompatible-pointer-types",
        "-Wno-error=incompatible-function-pointer-types", "-Wno-error=return-mismatch"})
    args.push_back(a);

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
      if (ext == ".c" || ext == ".h" || ext == ".i") {
        res.tu.lang = "c";
      } else if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c++" || ext == ".hpp" ||
                 ext == ".hh" || ext == ".hxx" || ext == ".ii") {
        res.tu.lang = "c++";
      }
    }
  }

  Lowering lowering(*res.tu.arena, tu, &covSet);
  lowering.skipSystemBodies = opts.skipSystemHeaderBodies;
  lowering.linkage = opts.linkage;
  res.tu.root = lowering.run(tuCursor);
  res.tu.droppedChildren = lowering.countDropped(tuCursor);
  res.tu.unhandledKinds = std::move(lowering.unhandled);
  res.tu.symbols = std::move(lowering.symbols);
  res.tu.fieldNames = std::move(lowering.fieldNames);
  res.tu.declCount = lowering.declCount();
  res.tu.nesting = lowering.deepest;
  midend::inferNoReturn(res.tu); // same-TU wrappers, before anyone builds a CFG
  res.tu.macroSpellings = std::move(lowering.macroSpellings);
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

  for (const ir::SourceLocation& at : lowering.tooDeep) {
    const std::string message =
        "nesting deeper than " + std::to_string(kMaxNesting) + " levels; not analysed completely";
    res.errors.push_back(
        {"error", at.file, static_cast<int>(at.line), static_cast<int>(at.col), message});
    res.tu.diagnostics.push_back({ir::Diagnostic::Severity::Error, message, at});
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
  struct SystemCtx {
    CXTranslationUnit tu;
    std::set<std::string>* out;
  } systemCtx{tu, &res.tu.systemHeaders};
  clang_getInclusions(
      tu,
      +[](CXFile file, CXSourceLocation*, unsigned, CXClientData data) {
        auto& ctx = *static_cast<SystemCtx*>(data);
        if (clang_Location_isInSystemHeader(clang_getLocationForOffset(ctx.tu, file, 0)))
          ctx.out->insert(cxstr(clang_getFileName(file)));
      },
      &systemCtx);

  clang_disposeTranslationUnit(tu);
  clang_disposeIndex(index);

  res.ok = true;
  return res;
}

} // namespace kagami::frontend