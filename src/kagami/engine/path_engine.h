// src/kagami/engine/path_engine.h — shared path-sensitive engine (R02 / R10).
//
// Spec trace: docs/spec/02-architecture.md §4 (engine), §4.2 (integrity),
// §7.5 (budget); docs/review/0001 R02, R10.
//
// One run explores one function along its CFG. Every path has its own state
// (see state.h); conditions refine it and prune infeasible branches; states
// that carry the same information are merged; loops are unrolled twice and
// then everything they modify becomes unknown. Checkers only implement hooks:
// they read the state of the current path and report a sink, and the engine
// builds the event trace of that path.
//
// With a Program (T-88) calls of functions defined in the unit are explored
// from the caller's state, hooks included, and loops whose bound the path
// decides are run through instead of being generalised.

#pragma once

#include "analysis/budget.h"
#include "analysis/defect.h"
#include "engine/program.h"
#include "engine/state.h"
#include "ir/ir.h"
#include "midend/cfg.h"

#include <cstddef>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace kagami::engine {

struct Limits {
  size_t statesPerBlock = 48; ///< distinct states explored per CFG block
  size_t steps = 20000;       ///< statements and conditions per function
  size_t forks = 64;          ///< paths one expression may split into
  // Calls explored from their call sites (RunOptions::program).
  int depth = 4;             ///< nested calls
  size_t calleeBlocks = 120; ///< CFG blocks of an explored callee
  size_t calleeSteps = 1000; ///< steps of one call, nested ones included
  size_t inlineSteps = 3000; ///< steps in callees per root function
  size_t calleeStates = 8;   ///< distinct states per CFG block of a callee
  size_t calleeReturns = 6;  ///< distinct states a call may leave
  int iterations = 256;      ///< loop iterations run through as they are
};

Limits limitsForLevel(analysis::CheckLevel level);

/// Crash: a certain null dereference; only objects already lost count.
enum class ExitKind { Return, EndOfBody, Throw, Crash };

/// A dereference (`*p`, `p->m`, `p[i]`), or a library call reading `p`.
struct DerefEvent {
  const ir::Node* node = nullptr; ///< the dereferencing expression
  Value pointer;
  RegionId target = 0;    ///< object pointed to (0: none)
  std::string name;       ///< source text of the pointer
  std::vector<int> decls; ///< variables the pointer expression reads
  bool byCall = false;    ///< the dereference happens inside a callee
  bool write = false;     ///< the access stores
};

/// free / fclose / delete / realloc of an object (null pointers excluded).
struct ReleaseEvent {
  const ir::Node* node = nullptr;
  Value pointer;
  RegionId target = 0;
  Object before; ///< state of the object before this release
  Family family = Family::None;
  std::string name;
  std::vector<int> decls;
};

/// A release of memory that no allocator handed out at this address.
struct InvalidReleaseEvent {
  const ir::Node* node = nullptr;
  int cwe = 590; ///< 590: not from the heap, 761: not the start of the block
  std::string name;
  std::vector<int> decls;
  RegionId target = 0;
};

/// Integer division or remainder.
struct DivideEvent {
  const ir::Node* node = nullptr;
  Value divisor;
  std::string name;
  std::vector<int> decls;
  bool floating = false; ///< floating-point division: no trap, an infinity
};

/// `new T[n]`, or a variable length array.
struct SizeEvent {
  const ir::Node* node = nullptr; ///< the expression or declaration
  const ir::Node* expr = nullptr; ///< the size expression
  Value size;
};

struct UninitEvent {
  const ir::Node* node = nullptr;
  std::string name;
  std::vector<int> decls;
  const ir::Type* type = nullptr; ///< type of the place read
  RegionId region = 0;            ///< place read (0: the pointer itself)
};

/// Binary / unary / ++ / -- operator, or a conversion to another type, before
/// its result is used.
struct OperatorEvent {
  const ir::Node* node = nullptr;
  Value lhs, rhs;
  const ir::Type* convertTo = nullptr; ///< conversion of `lhs` (cast, store, return)
  const ir::Node* loop = nullptr;      ///< `node` is the condition of this loop
};

/// Subscript: the pointer it indexes (an array has decayed) and the index.
struct IndexEvent {
  const ir::Node* node = nullptr;
  Value pointer;
  Value index;
  bool access = true; ///< false: only the address is taken
  bool write = false; ///< the access stores
};

/// Call of a named function, before its effects. A member function is named
/// ".open", a constructor "new:<type>"; neither matches a C function.
struct CallEvent {
  const ir::Node* node = nullptr;
  std::string name;
  std::vector<Value> args;
};

/// Arguments of a scanf-family call that take a text of any length ("%s").
std::vector<size_t> unboundedTextOutputs(const CallEvent& event);

/// `+`, `-`, `++`, `--` on a pointer by a non-zero amount, or the address of a
/// member or element of one (`&p->m`, `&p[i]`).
struct PointerArithEvent {
  const ir::Node* node = nullptr; ///< the operation
  Value pointer;
  std::string name;       ///< source text of the pointer
  std::vector<int> decls; ///< variables the pointer expression reads
};

/// A return statement with a value, before the value leaves the function.
struct ReturnEvent {
  const ir::Node* node = nullptr;
  Value value;
};

/// An object still allocated and unreachable for callers when a path ends.
struct LeakEvent {
  RegionId region = 0;
  Object object;
  ExitKind exit = ExitKind::Return;
  const ir::Node* exitNode = nullptr;
  /// Set when `x = realloc(x, n)` here lost the block on failure.
  const ir::Node* reallocation = nullptr;
};

/// An `if` condition that went the same way on every explored path. Only
/// delivered when the function was explored completely.
struct ConditionSummary {
  const ir::Node* node = nullptr; ///< condition expression
  const ir::Node* stmt = nullptr; ///< the if statement
  bool outcome = false;
  std::string subject;         ///< first variable or member it reads
  std::vector<int> decls;      ///< variables it reads
  bool pointerSubject = false; ///< the subject is a pointer
  Nullness nullness = Nullness::Unknown;
  std::string rangeText;        ///< known integer range of the subject
  bool fromDeref = false;       ///< decided only by an earlier dereference
  bool fromLength = false;      ///< decided by a string length the engine worked out
  bool nullTest = false;        ///< p, !p, p == 0, p != 0
  bool freshAssignment = false; ///< on every path: assigned, then not read
  bool inMacro = false;         ///< the `if` is written in a macro's definition
};

/// A path reports success and leaves an allocation that may have failed in
/// memory of its caller's, which nothing on the path has tested.
struct UncheckedStoreEvent {
  const ir::Node* node = nullptr;  ///< the return (or the function, at its end)
  const ir::Node* alloc = nullptr; ///< the allocating call
  std::string name;                ///< member the block is in ("" : `*out`)
};

class Engine;

/// What a hook may ask about the current path, and how it reports.
class Context {
 public:
  const State& state() const;
  const Universe& universe() const;
  const ir::Node& function() const;
  /// The function did not parse completely: "on every path", "null on this
  /// path", "never written" and "never released" rest on statements that may
  /// be missing.
  bool incomplete() const;
  /// An allocation result given to code that may have tested it.
  bool handed(const Value& v) const;
  Nullness nullness(const Value& v) const;
  std::optional<midend::IntRange> range(const Value& v) const;
  /// Only what the path established, not the range of the type.
  std::optional<midend::IntRange> knownRange(const Value& v) const;
  /// The same with what a callee's own tests showed: only for dropping a claim.
  std::optional<midend::IntRange> testedRange(const Value& v) const;
  /// In a callee: an external predicate of the caller's was true of `v`.
  bool vouched(const Value& v) const;
  std::optional<midend::IntType> intType(const Value& v) const;
  /// The variable the expression around `node` computes ("" when none).
  std::string targetName(const ir::Node& node) const;
  const Facts* facts(const Value& v) const;
  const Object* objectAt(RegionId region) const;
  /// The number itself came from outside the program or from rand().
  std::optional<Taint> taintOf(const Value& v) const;
  /// The memory `pointer` leads to holds data from outside the program.
  std::optional<Taint> textTaint(const Value& pointer) const;
  /// "heap1", "res1": stable per allocation site.
  std::string token(RegionId region) const;

  struct Report {
    analysis::Defect defect;                   ///< checker, taxonomy, integrity, notes
    const ir::Node* sink = nullptr;            ///< gives location and sinkAnchor
    const ir::Node* cause = nullptr;           ///< distinguishes reports at one sink
    const ir::Node* eventAt = nullptr;         ///< place of the last event, if not sink
    std::string eventKind;                     ///< kind of the last event
    std::string symbol, value;                 ///< of the last event
    RegionId region = 0;                       ///< object the trace is about
    std::vector<int> decls;                    ///< variables the trace is about
    std::vector<analysis::DefectEvent> before; ///< events the path does not record
    const ir::Node* origin = nullptr;          ///< where the tainted data entered
  };
  void report(Report r);

 private:
  friend class Engine;
  Engine* engine_ = nullptr;
  const State* state_ = nullptr;
  size_t checker_ = 0;
};

class Hooks {
 public:
  virtual ~Hooks() = default;
  virtual void onDeref(Context&, const DerefEvent&) {}
  virtual void onRelease(Context&, const ReleaseEvent&) {}
  virtual void onInvalidRelease(Context&, const InvalidReleaseEvent&) {}
  /// A library function working on a descriptor (read, write, ...).
  virtual void onHandleUse(Context&, const DerefEvent&) {}
  virtual void onDivide(Context&, const DivideEvent&) {}
  virtual void onUninitRead(Context&, const UninitEvent&) {}
  virtual void onOperator(Context&, const OperatorEvent&) {}
  virtual void onIndex(Context&, const IndexEvent&) {}
  virtual void onCall(Context&, const CallEvent&) {}
  virtual void onLeak(Context&, const LeakEvent&) {}
  virtual void onCondition(Context&, const ConditionSummary&) {}
  virtual void onPointerArith(Context&, const PointerArithEvent&) {}
  virtual void onReturn(Context&, const ReturnEvent&) {}
  virtual void onSize(Context&, const SizeEvent&) {}
  virtual void onUncheckedStore(Context&, const UncheckedStoreEvent&) {}
};

struct UserModels; // engine/external_models.h
class Members;
class WrapperFacts;

struct RunOptions {
  Limits limits;
  const ir::TranslationUnit* tu = nullptr;    ///< enum constants; may be null
  analysis::AnalysisBudget* budget = nullptr; ///< extra shared step budget
  /// Callee name → definition: calls are followed one level (executor only).
  const std::map<std::string, const ir::Node*>* inlineCallees = nullptr;
  Program* program = nullptr; ///< the unit's functions and globals (T-88)
  /// Which members hold the sizes of which (T-96).
  const Members* members = nullptr;
  /// What the unit's functions are; without one the Program's is asked.
  WrapperFacts* facts = nullptr;
  bool keepExitStates = false; ///< keep variables and collect exit states
  /// declIds of functions of this TU that may return null.
  const std::set<int>* nullReturners = nullptr;
  const UserModels* models = nullptr; ///< what a configuration names (T-95)
  bool incomplete = false;            ///< see Context::incomplete
};

/// Where a defect was found: what makes two reports the same one.
struct ReportSite {
  int sink = -1, cause = -1;          ///< node ids
  const ir::Node* function = nullptr; ///< contains the sink
  bool condition = false;             ///< from a ConditionSummary
};

struct RunResult {
  std::vector<std::vector<analysis::Defect>> defects; ///< parallel to the hooks
  std::vector<std::vector<ReportSite>> sites;         ///< parallel to defects
  /// Every `if` of the function was seen going both ways. A run which knows
  /// less takes no fewer of them, so it has no condition to report either.
  bool conditionsSettled = false;
  /// The Program was used: the result differs from the function on its own.
  bool contextual = false;
  bool truncated = false;       ///< a limit cut the exploration short
  bool budgetExhausted = false; ///< RunOptions::budget ran out
  size_t steps = 0;
  size_t states = 0; ///< block states explored
  bool forkedOnUnknown = false;
  bool widened = false; ///< a loop was generalised
  std::vector<State> exits;
  std::shared_ptr<Universe> universe;
  std::map<std::string, int> variables; ///< name → declId (locals, parameters)
  std::map<int, std::string> names;     ///< declId → name, fields included
  std::map<RegionId, std::string> tokens;
  /// Exit states keep the returned value under this region key.
  static constexpr int kReturnSlot = -2;
};

/// declIds of the functions of `fns` with a pointer result that return null
/// on some path: a literal, or the unchecked result of a call that may.
std::set<int> nullReturningFunctions(const std::vector<ir::Node*>& fns, const RunOptions& options);

/// Explore `cfg` (of Function node `fn`) once for all hooks.
RunResult run(const midend::Cfg& cfg, const ir::Node& fn, const std::vector<Hooks*>& hooks,
              const RunOptions& options = {});

} // namespace kagami::engine
