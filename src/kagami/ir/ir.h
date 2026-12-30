// KAGAMI — TU-IR v0 (Phase 0)
//
// The frontend (libclang) lowers C/C++ translation units into this IR.
// The IR is the isolation boundary between frontend backends and the
// mid-end / checkers (spec: 02-architecture §2–3, ADR D1/D2).
//
// Ownership: all Nodes and Types live in an Arena; pointers are stable.

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace kagami::ir {

// ---------------------------------------------------------------------------
// Source locations
// ---------------------------------------------------------------------------

struct SourceLocation {
  std::string file;
  unsigned line = 0;
  unsigned col = 0;
  unsigned offset = 0;

  bool valid() const { return line != 0; }
  std::string str() const; // "file:line:col" ("" when invalid)
};

// ---------------------------------------------------------------------------
// Types (interned in the Arena)
// ---------------------------------------------------------------------------

struct Type {
  enum class Kind {
    Void,
    Bool,
    Char,
    SChar,
    UChar,
    Short,
    UShort,
    Int,
    UInt,
    Long,
    ULong,
    LongLong,
    ULongLong,
    Int128,
    UInt128,
    Float,
    Double,
    LongDouble,
    WChar,
    Char16,
    Char32,
    Pointer,
    Array,
    ConstantArray,
    IncompleteArray,
    Function,
    Record,
    Enum,
    Typedef,
    Elaborated,
    Unresolved,
    Dependent,
  };

  Kind kind = Kind::Unresolved;
  std::string name;     ///< record/enum/typedef name (when known)
  std::string spelling; ///< clang type spelling (fidelity)

  Type* pointee = nullptr;           ///< Pointer
  Type* elementType = nullptr;       ///< Array family
  std::optional<uint64_t> arraySize; ///< Array family (nullopt: incomplete)

  Type* returnType = nullptr;    ///< Function
  std::vector<Type*> paramTypes; ///< Function

  Type* base = nullptr; ///< Typedef/Elaborated underlying (best effort)

  unsigned sizeBytes = 0;  ///< clang Type_getSizeOf (0 = unknown)
  unsigned alignBytes = 0; ///< clang Type_getAlignOf (0 = unknown)

  // Canonical type (clang_getCanonicalType): typedefs/auto resolved.
  Kind canonicalKind = Kind::Unresolved; ///< References map to Pointer
  unsigned bitWidth = 0;                 ///< sizeof * 8 (0 = unknown / no size)
  bool isSigned = false;                 ///< Signed integer, enum or floating type
  bool isPointer = false;                ///< Pointer (not a reference or array)
  bool isPod = false;                    ///< default initialisation writes nothing
  bool isUnion = false;

  const char* kindName() const;
};

// ---------------------------------------------------------------------------
// Nodes (statements / expressions / declarations / TU)
// ---------------------------------------------------------------------------

struct Node {
  enum class Kind {
    TranslationUnit,
    // Declarations
    Function,
    ParmVar,
    Var,
    Field,
    Record,
    Enum,
    EnumConstant,
    Typedef,
    Namespace,
    LinkageSpec,
    // Statements
    Compound,
    If,
    While,
    DoWhile,
    For,
    Switch,
    Case,
    Default,
    Return,
    Break,
    Continue,
    Goto,
    Label,
    DeclStmt,
    ExprStmt,
    NullStmt,
    Attributed,
    // Expressions
    Binary,
    Unary,
    SizeOf,
    Call,
    MemberRef,
    ArraySubscript,
    DeclRef,
    IntegerLiteral,
    FloatingLiteral,
    CharacterLiteral,
    StringLiteral,
    BoolLiteral,
    ImplicitValueInit,
    Cast,
    Construct,
    InitList,
    ParenExpr,
    Unexposed,
    // T-74 (R04). Child layouts (kids):
    NullLiteral, ///< nullptr / __null; intValue = 0; no kids
    Conditional, ///< [cond, then, else]
    New,         ///< [placement args..., array size?, initializer?]
    Delete,      ///< [operand]
    Try,         ///< [Compound body, Catch...]
    Catch,       ///< [Var exception (absent for `...`), Compound handler]
    Throw,       ///< [operand?]  (no kids: rethrow)
    ForRange,    ///< [Var loop variable, range expression, body]
    Lambda,      ///< [capture initializers...]; body in lambdaFn
    MemberInit,  ///< name = member; [initializer] (constructor init list)
  };

  Kind kind = Kind::Unexposed;
  int id = -1; ///< Sequential id within the arena (dump / references)
  SourceLocation loc;
  std::vector<Node*> kids; ///< Owned by the arena, source order

  std::string name; ///< Decl/label/enum name; Unexposed: cursor kind
  /// MemberRef of a member function: its name (`name` names fields only).
  std::string method;
  /// Function: qualified name, template arguments and canonical types. Used to
  /// identify it across runs; may hold positions of unnamed types.
  std::string identity;
  std::string opSpelling; ///< Binary/Unary operator text ("+", "!"), SizeOf
  Type* type = nullptr;   ///< Type of var/field/param/call/declref/literal/cast
  /// Integer/character/bool literal, EnumConstant, Case; empty when unknown.
  std::optional<long long> intValue;
  std::optional<double> floatValue;   ///< FloatingLiteral
  std::optional<long long> sizeValue; ///< SizeOf: sizeof / alignof as clang computed it
  /// Literals: the literal's own text as spelled (in the macro definition for
  /// a macro body); empty when clang only has it in a scratch buffer.
  std::string stringValue;
  bool isLineNumber = false;  ///< IntegerLiteral from __LINE__ (moves with edits)
  int refId = -1;             ///< DeclRef target node id (-1 = unresolved)
  long long fieldOffset = -1; ///< MemberRef: offset of the field in bytes (-1 = unknown)
  bool isImplicit = false;    ///< Implicit cast, etc.
  bool isEntry = false;       ///< Function: known program entry point
  bool isExported = false;    ///< Function: external/public reachability root
  bool isInternal = false;    ///< Function, Var: internal linkage (or a static local)
  bool isVirtual = false;     ///< Function: a virtual member function
  /// Never returns: Function, and DeclRef/MemberRef naming one. Set from the
  /// declaration; midend::inferNoReturn adds same-TU inferred functions.
  bool isNoReturn = false;
  unsigned endOffset = 0; ///< Function: file offset where the definition ends

  /// Identity of the declaration this node declares or references: one id
  /// per canonical clang declaration, unique within the TU, so shadowed
  /// names differ. Set on decl nodes, DeclRef, MemberRef, MemberInit (the
  /// field) and constructor calls (the constructor) (-1 = none).
  int declId = -1;
  /// Operands that are never evaluated (sizeof, alignof, noexcept, decltype,
  /// constant array bounds, non-polymorphic typeid). Deliberately not in
  /// `kids`, so runtime checkers cannot report inside them; every node in
  /// these subtrees has isUnevaluated set.
  std::vector<Node*> unevaluatedKids;
  bool isUnevaluated = false;
  bool isSystemHeader = false;    ///< Declaration located in a system header (T-81)
  Node* lambdaFn = nullptr;       ///< Lambda: the body as a Function [ParmVar..., Compound]
  std::vector<Node*> refCaptures; ///< Lambda: DeclRef per by-reference capture
  /// Record declared inside a function: its member functions. Like lambda
  /// bodies they do not run where they are written, so they are not in `kids`.
  std::vector<Node*> localMethods;
  bool isArrayForm = false;      ///< New/Delete: new[] / delete[]
  bool nonZeroOffset = false;    ///< MemberRef: a field that does not start its record
  bool isPlacement = false;      ///< New: placement form (no heap allocation)
  bool hasStaticStorage = false; ///< Var: static or extern storage

  const char* kindName() const;
  bool isDecl() const;
  bool isStmt() const;
};

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

struct Diagnostic {
  enum class Severity { Ignored, Note, Warning, Error, Fatal };
  Severity severity = Severity::Note;
  std::string message; ///< Formatted (with caret) message text
  SourceLocation loc;
};

// ---------------------------------------------------------------------------
// Arena
// ---------------------------------------------------------------------------

class Arena {
 public:
  Node* makeNode(Node::Kind kind, SourceLocation loc = {});
  Type* makeType(Type::Kind kind);

  int nodeCount() const { return static_cast<int>(nodes_.size()); }

  Node* node(int id) {
    return (id >= 0 && id < static_cast<int>(nodes_.size())) ? nodes_[id].get() : nullptr;
  }

 private:
  std::vector<std::unique_ptr<Node>> nodes_;
  std::vector<std::unique_ptr<Type>> types_;
};

// ---------------------------------------------------------------------------
// Translation unit
// ---------------------------------------------------------------------------

/// T-89: what the linker knows a function or variable by.
struct Symbol {
  std::string name;      ///< mangled name
  std::string signature; ///< canonical type
  bool external = false; ///< other units can refer to it
};

struct TranslationUnit {
  std::string file;
  std::string lang; ///< "c" | "c++" | other
  std::string std;
  Node* root = nullptr; ///< Node of Kind::TranslationUnit
  /// Files (spelled as in SourceLocation::file) clang treats as system headers.
  std::set<std::string> systemHeaders;
  /// Macro expansions: node position (file, line, col) → where the token is
  /// spelled in the macro definition (only when that is another line).
  std::map<std::tuple<std::string, unsigned, unsigned>, SourceLocation> macroSpellings;
  std::vector<Diagnostic> diagnostics;
  /// Cursor kinds lowered as opaque Unexposed nodes (children kept): name → count.
  std::map<std::string, unsigned> unhandledKinds;
  /// Expression/statement cursors the lowering did not visit (expected: 0).
  unsigned droppedChildren = 0;
  /// T-89, filled when ParseOptions::linkage is set: functions and variables
  /// with linkage, and fields ("record.field"), by declId.
  std::map<int, Symbol> symbols;
  std::map<int, std::string> fieldNames;
  int declCount = 0;            ///< declIds are below this
  int nesting = 0;              ///< deepest level of the tree as lowered (T-99)
  std::unique_ptr<Arena> arena; ///< Owns all nodes and types
};

/// Skip ParenExpr and single-child Unexposed (implicit cast) wrappers.
const Node* stripWrappers(const Node* n);

/// nullptr, __null, literal 0, or a pointer cast of one (`((void*)0)`).
bool isNullConstant(const Node* n);

} // namespace kagami::ir