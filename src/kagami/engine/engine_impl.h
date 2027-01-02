// src/kagami/engine/engine_impl.h — internals of the path engine.
//
//   path_engine.cpp  exploration: blocks, edges, loops, merging, exits
//   call.cpp         calls explored from their call sites
//   eval.cpp         expression and condition evaluation
//   semantics.cpp    values, facts, memory
//   trace.cpp        reports and event traces

#pragma once

#include "engine/members.h"
#include "engine/path_engine.h"

#include <functional>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace kagami::engine {

class WrapperFacts;

using NodeSet = std::unordered_set<const ir::Node*>;

/// One step recorded on a path; the chain is a tree in an arena.
struct PathEvent {
  enum class Kind { Assign, Alloc, Branch, Free, Escape, Havoc, Decl, Source, Flow, Call, Return };
  Kind kind = Kind::Assign;
  const ir::Node* node = nullptr; ///< where it happened
  const ir::Node* stmt = nullptr; ///< Branch: the controlling statement; Return: the call
  int target = -1;                ///< declId written / released
  RegionId region = 0;            ///< object concerned
  std::vector<int> sources;       ///< declIds the written value reads
  std::string text;               ///< assigned value or condition text
  bool taken = false;             ///< Branch
  bool accumulates = false;       ///< the old value stays a cause (x += y, x++)
  std::int32_t prev = -1;
};

/// An lvalue.
struct Place {
  RegionId region = 0; ///< 0: unknown memory
  const ir::Type* type = nullptr;
  int decl = -1; ///< set when it is a variable itself
  std::string name;
  std::vector<int> refs; ///< variables naming it
  bool unionMember = false;
  /// `&p[i]` with an unknown or negative `i`: the address is `p + i`.
  std::optional<Value> address;
  /// `*p` of a character: the pointer it is read through.
  SymId through = 0;
};

struct Out {
  State state;
  Value value;
};
struct PlaceOut {
  State state;
  Place place;
};
struct CondOut {
  State state;
  bool truth = false;
};
using Outs = std::vector<Out>;
using Places = std::vector<PlaceOut>;
using Conds = std::vector<CondOut>;

enum class CmpOp { Eq = 0, Lt = 1, Le = 2 };

/// What a call does to taint, worked out from the state before it (taint.cpp).
struct TaintStep {
  enum class Op { Set, Add, Clear, Remember, Result, ResultText };
  Op op = Op::Set;
  Value to; ///< the pointer whose memory changes
  Taint taint;
  std::vector<int> toDecls, fromDecls; ///< for the trace
};
struct TaintPlan {
  const ir::Node* call = nullptr;
  std::vector<TaintStep> steps;
};

/// What the whole exploration saw of one `if` condition.
struct ConditionLog {
  bool sawTrue = false, sawFalse = false;
  bool fresh = true;
  bool seen = false;
  ConditionSummary summary;
  std::int32_t event = -1; ///< path of the first observation
};

/// What exploring a CFG needs to know of it; the same for every activation.
struct Shape {
  std::vector<int> order; ///< reverse postorder number per block
  std::set<std::pair<unsigned, unsigned>> backEdges;
  /// Per loop header: everything that can run between two visits of it.
  std::map<unsigned, std::vector<const ir::Node*>> loopBodies;
  std::vector<std::set<int>> live; ///< declIds referenced from each block on
};

/// One activation: the function explored on its own, or a call of one.
struct Frame {
  const midend::Cfg* cfg = nullptr;
  const ir::Node* fn = nullptr;
  const Shape* shape = nullptr;
  Frame* parent = nullptr;
  const State* before = nullptr; ///< a callee: the caller's state at the call
  int depth = 0;
  RegionId self = 0;                  ///< the object `this` points to
  const std::set<int>* own = nullptr; ///< automatic variables and parameters
  size_t stepLimit = 0;               ///< bound of Engine::inlineSteps_
  bool failed = false;                ///< a limit cut this call short
  bool readsInput = false;            ///< it has looked at characters from outside
  bool outOfSteps = false;            ///< the limit was stepLimit
  size_t failedAt = 0;                ///< Engine::inlineSteps_ when it first failed
  bool failedBySteps = false;         ///< the first limit it met was stepLimit
  std::vector<std::unordered_set<std::string>> visited;
  std::vector<size_t> plain; ///< per block: states outside a loop run through
  std::map<std::pair<int, std::uint64_t>, std::pair<unsigned, State>> work;
  std::uint64_t sequence = 0;

  // Calls only: the state at entry, to tell what the callee did from what the
  // caller knew, and the states that returned.
  const ir::Node* call = nullptr;
  SymId symsBefore = 0;
  std::set<RegionId> heapBefore;
  FlatMap<SymId, Facts> entryFacts;
  size_t entryRelations = 0;
  unsigned entrySplits = 0;
  FlatMap<unsigned, Loop> loops; ///< of the caller
  Outs returns;
  std::vector<std::string> returnKeys; ///< parallel to returns
};

/// Does `callee` name a function? libclang gives builtins a type of their own;
/// those with a model (glibc's alloca is one) count too.
bool isFunctionName(const ir::Node* callee);
/// True for Binary spellings that assign.
bool isAssignOp(const std::string& op);
bool isComparisonOp(const std::string& op);
const ir::Node* strip(const ir::Node* n);
/// `*__ctype_b_loc()`, what glibc's isalnum and friends index.
bool isClassTable(const ir::Node* n);
/// `++x` / `--x`, as opposed to `x++` / `x--`.
bool isPrefix(const ir::Node& unary);
std::string exprText(const ir::Node* n);
bool isPointerType(const ir::Type* t);
bool isArrayType(const ir::Type* t);
bool isRecordType(const ir::Type* t);
bool isReferenceType(const ir::Type* t);
bool isFloatType(const ir::Type* t);
/// Type of an expression, looking through untyped wrappers.
const ir::Type* typeOf(const ir::Node* n);
/// Size of what a pointer or array expression points to (void: 1, unknown: 0).
long long pointeeBytes(const ir::Node* expr);
/// A standard sequence or map, whose elements may be followed (containers.cpp).
bool isContainerType(const ir::Type* type);

class Engine {
 public:
  Engine(const midend::Cfg& cfg, const ir::Node& fn, const std::vector<Hooks*>& hooks,
         const RunOptions& options);
  RunResult run();

 private:
  friend class Context;

  // --- setup (path_engine.cpp) ----------------------------------------------
  void collectDeclarations(const ir::Node& fn);
  const Shape& shapeOf(const midend::Cfg& cfg);
  static void findLoops(const midend::Cfg& cfg, Shape& shape);
  void explore(Frame& f, std::vector<State> initial);
  void processBlock(Frame& f, unsigned block, State state);
  void leaveBlock(Frame& f, unsigned block, State state);
  static void unproven(State& after, const State& before);
  static bool counting(const ir::Node* cond);
  void follow(Frame& f, unsigned from, const midend::CfgEdge& e, State state);
  /// `test`: the condition at the loop head; `latch`: the statements before
  /// the back edge.
  void widen(State& st, const std::vector<const ir::Node*>& code, const ir::Node* test,
             const std::vector<ir::Node*>& latch);
  /// Takes from `gone` the memory that equals a variable the loop assigns
  /// nowhere: the iterations explored did not write it, and the equality is
  /// taken to hold after any number of them (`data = c->store` outside).
  void keepAliased(const State& st, std::vector<RegionId>& gone,
                   const std::set<int>& written) const;
  /// `live` restricts the variables `own`; other frames' variables are kept.
  void collect(State& st, const std::set<int>* live, const std::set<int>* own);
  std::string fingerprint(const State& st) const;
  void exitPath(State st, ExitKind kind, const ir::Node* node, const Value& value);
  void finishConditions();
  /// Allocations this successful path leaves with the caller untested.
  void uncheckedStores(const State& st, const ir::Node* node, const Value& value);
  /// The condition goes the way `outcome` says after the statements that
  /// always lead to it, whatever was before them: no path left unexplored can
  /// make it go the other way.
  bool decidedLocally(const ir::Node* cond, bool outcome);
  /// Leaks of objects nothing refers to any more, on a path that traps.
  void lostObjects(const State& st, const ir::Node* at);
  bool step();
  /// A limit cut the current activation short. A call is still explored as
  /// far as the limits go, for what is found on the way (T-110); only its
  /// result is not used.
  void truncate() {
    if (!frame_ || frame_->depth <= 0) {
      truncated_ = true;
      return;
    }
    if (!frame_->failed)
      frame_->failedAt = inlineSteps_;
    frame_->failed = true;
  }

  // --- calls (call.cpp) -----------------------------------------------------
  /// The definition a call of `callee` (a declaration id) may be explored in.
  const ir::Node* bodyOf(int declId, const std::string& name) const;
  /// The states and values after `call` ran `fn` on `st`; nothing when it was
  /// not explored completely and the caller has to assume anything.
  std::optional<Outs> exploreCall(const State& st, const ir::Node* call, const ir::Node& fn,
                                  const std::vector<Value>& args, const std::vector<Place>& refs,
                                  RegionId self);
  /// A path of the current call returns `value`.
  void markStoredNulls(State& st);
  bool answersCall(const ir::Node& fn, const ir::Node* ret, const ir::Node* call);
  void leaveCallee(State st, Value value, const ir::Node* at);
  /// Objects the call allocated: lost in it, or now the caller's.
  void settleObjects(State& st, const Value& value, const ir::Node* at);
  Value constantValue(const State& st, const ir::Node& var);

  // --- statements and expressions (eval.cpp) --------------------------------
  std::vector<State> exec(Frame& f, State st, const ir::Node* s);
  void declare(State st, const ir::Node* var, std::vector<State>& out);
  /// The state a function with `goto` or `switch` starts with: a local whose
  /// declaration is jumped over is there, and was never written.
  void declareSkippable(State& st, const ir::Node& fn);
  Outs eval(State st, const ir::Node* n);
  /// `access`: false when only the address is taken (no dereference).
  Places place(State st, const ir::Node* n, bool access);
  /// Store and record the write; `rhs` is the expression the value came from.
  void assign(State& st, const Place& p, Value v, const ir::Node* node, const ir::Node* rhs,
              bool accumulates);
  void pointerArith(const State& st, const ir::Node* n, const ir::Node* expr, const Value& pointer);
  void divide(State& st, const ir::Node* n, const ir::Node* divisorExpr, const Value& d);
  /// `field` was read as `pointer`: the block it points to is as large as the
  /// member that counts it says.
  void sizeMember(State& st, const Place& field, const Value& pointer);
  /// The number in `a[id].n`, which counts a member block: the same value as
  /// long as `a`, `id` and the memory are the same, so that a test of it still
  /// holds where the block is used.
  Value countAt(const State& st, RegionId region, const std::string& name,
                const std::vector<int>& refs, const ir::Type* type);
  /// Memory that may hold such a number was written.
  void countsChanged(State& st) { st.writes = ++writes_; }
  long long writes_ = 0;
  /// Computed from what a function without a body here returned.
  bool fromCall(const Value& v, int depth) const;
  /// After a shift the amount is taken to have been in range.
  void shifted(State& st, const ir::Node* left, const Value& amount);
  Conds condition(State st, const ir::Node* n, const ir::Node* stmt);
  /// The function's own test of a value makes what a callee learned its own.
  /// A callee's test of a value of its caller's does not.
  void confirm(State& st, const Value& v) {
    if (v.isSym() && !(inCallee() && (v.id < frame_->symsBefore || inputs_.count(v.id)))) {
      // Testing a result already known (`level - 1` of a level found to be 0)
      // tells nothing.
      Facts* f = st.facts.find(v.id);
      if (f && !(u_.sym(v.id).interned && f->range && f->range->lo == f->range->hi))
        f->assumed = false;
    }
  }
  Conds branchValue(State st, const Value& v, const ir::Node* n, const ir::Node* stmt);
  Conds branchCompare(State st, const std::string& op, const Value& a, const Value& b,
                      const ir::Node* n, const ir::Node* stmt);
  Outs evalUnary(State st, const ir::Node* n);
  Outs evalBinary(State st, const ir::Node* n);
  Outs evalAssign(State st, const ir::Node* n);
  Outs evalCall(State st, const ir::Node* n);
  Outs evalConstruct(State st, const ir::Node* n, const ir::Node& ctor);
  Outs evalOperatorCall(State st, const ir::Node* n, const ir::Node* op);
  void handOver(State& st, RegionId object);
  /// `arg` bound to a reference or only discarded: evaluated without reading
  /// a variable that was never written.
  Outs evalUnread(State st, const ir::Node* arg);
  /// `target`: the body the call runs, when known; `self`: its object.
  Outs applyCall(State st, const ir::Node* call, const ir::Node* callee, std::vector<Value> args,
                 const std::vector<Place>& refs, const ir::Node* target, RegionId self);
  /// The model of the library function a call means, if it means one.
  const FunctionModel* modelOf(const ir::Node* call, const ir::Node* callee,
                               const std::vector<Value>& args, const ir::Node* target) const;
  /// The effects of a call that is not followed, apart from taint.
  Outs applyEffects(State st, const ir::Node* call, const ir::Node* callee, std::vector<Value> args,
                    const std::vector<Place>& refs, const ir::Node* target);
  Outs evalNew(State st, const ir::Node* n);
  Outs classTest(State st, const ir::Node* n);
  Outs evalDelete(State st, const ir::Node* n);
  void readPrinted(State& st, const ir::Node* call, const std::vector<Value>& args);
  bool inCallee() const { return frame_ && frame_->depth > 0; }
  /// What is known of the unit's functions (null: nothing).
  WrapperFacts* wrapperFacts() const;
  /// A parameter declared as an array, in a followed call: it is the pointer
  /// the caller gave (C adjusts its type).
  bool boundArray(int declId) const;
  /// In a callee: the facts it was entered with, where its own tests of a
  /// value of the caller's have since narrowed them.
  std::optional<Facts> heard(const State& st, const Value& v) const;
  void vouch(Conds& outs, const Value& result, const ir::Node* call) const;
  void noteMapFailed(Conds& outs, bool equal, const ir::Node* n, const Value& a, const Value& b);
  Outs havocExpression(State st, const ir::Node* n);
  /// Every operand in order, forking as needed.
  Outs evalAll(State st, const std::vector<ir::Node*>& kids);
  void cap(Outs& outs);
  void cap(Conds& outs);
  void cap(Places& outs);
  void logCondition(const State& before, const ir::Node* cond, const ir::Node* stmt,
                    const Conds& outs);

  // --- what runs by itself (scope.cpp) --------------------------------------
  const std::vector<const ir::Node*>& scopedObjects(const ir::Node& fn);
  /// Destructors of the local objects of `f` that exist when it is left at
  /// the return `at` (null: at its end).
  std::vector<State> leaveScope(Frame& f, State st, const ir::Node* at);
  void noteCreated(RegionId region, const ir::Type* type);
  /// The object `init` constructs for the reference at `reference`, or 0.
  RegionId madeTemporary(RegionId reference, const ir::Node* init);
  /// The class of the object at `region`, when it is known what it is.
  std::string dynamicType(RegionId region) const;

  // --- standard containers (containers.cpp) ---------------------------------
  bool isElementPlace(const Region& r) const;
  void emptyContainer(State& st, RegionId container);
  void spoilContainer(State& st, RegionId container);
  void putElement(State& st, RegionId place, const Value& v);
  Value element(State& st, RegionId place, const ir::Node* read);
  Place elementOf(RegionId container, const ir::Type* type, const Value* index, const ir::Node* n);
  std::optional<Places> elementReturned(State& st, const ir::Node* n);
  Places elementPlace(State st, const ir::Node* n, const ir::Node* container,
                      const ir::Node* index);
  std::optional<Outs> containerCall(State& st, const ir::Node* n, const ir::Node* callee);
  void walkContainer(State& st, const ir::Node* range);
  void declareContainer(State& st, const ir::Node* var, RegionId region);

  // --- what is no evidence (evidence.cpp) -----------------------------------
  /// The statement was written in a macro's definition, not in the function.
  bool fromMacro(const ir::Node* n) const;
  /// What `outs` learned is the test of a macro's author: it prunes paths only.
  void onlyAssumed(Conds& outs, const State& before) const;
  /// Notes which conditions of `fn` occur more than once.
  void watchConditions(const ir::Node& fn);
  /// `if (c)` went `truth`: a path that took the same condition the other way
  /// with nothing written in between is doubtful.
  void noteOutcome(State& st, const ir::Node* stmt, bool truth) const;
  void forgetOutcomes(State& st, int decl, int member) const;
  /// `if (p->prev) .. else head = p->next;` unlinks `p`: on the other arm the
  /// head is taken not to point at `p`.
  void unlinked(Conds& outs, const ir::Node* stmt);
  /// A loop that may run any number of times did not run.
  void skipped(State& after, const State& before, const std::vector<const ir::Node*>& body,
               const ir::Node* cond);
  /// A switch on an enumeration with a case for every value of it.
  bool coversEnum(const midend::CfgBlock& b);
  /// Variables only ever assigned constants in the loop: they stay precise.
  std::set<int> flagsOf(const std::vector<const ir::Node*>& code) const;
  /// Cursors only ever set to what the loop tests as non-null: `c = c->next`
  /// in `while (c && c->next)`.
  std::set<int> guardedCursors(const std::vector<const ir::Node*>& code) const;

  // --- values and memory (semantics.cpp) ------------------------------------
  Value fresh(const std::string& name, const ir::Type* type);
  bool isPointerValue(const Value& v) const;
  std::optional<midend::IntType> intTypeOfValue(const Value& v) const;
  Nullness nullness(const State& st, const Value& v) const;
  std::optional<midend::IntRange> range(const State& st, const Value& v) const;
  std::optional<midend::IntRange> knownRange(const State& st, const Value& v) const;
  RegionId targetOf(const Value& v);
  Value convert(State& st, Value v, const ir::Type* type);
  Value arithmetic(State& st, const std::string& op, const Value& a, const Value& b,
                   const ir::Type* type);
  std::optional<bool> decide(const State& st, CmpOp op, const Value& a, const Value& b,
                             int depth = 0) const;
  std::optional<bool> decideTruth(const State& st, const Value& v, int depth = 0) const;
  bool assume(State& st, const std::string& op, const Value& a, const Value& b, bool truth);
  bool assumeTruth(State& st, const Value& v, bool truth);
  /// `c` was found not to be NUL; false when it can only be the terminator.
  bool notTerminator(State& st, const Value& c);
  bool assumeBase(State& st, CmpOp op, const Value& a, const Value& b, bool truth);
  Value zeroFor(const Value& v) const;
  bool setNull(State& st, const Value& v);
  bool setNonNull(State& st, const Value& v);
  bool restrict(State& st, const Value& v, long long lo, long long hi, bool zeroCheck,
                bool openLow = false, bool openHigh = false);
  bool isOpen(const State& st, const Value& v, bool high) const;
  bool exclude(State& st, const Value& v, long long c);

  bool isPrivate(const State& st, RegionId region) const;
  Value load(State& st, const Place& p, const ir::Node* at);
  bool isByteOfWider(const Value& v, const ir::Type* type) const;
  void noteOptional(const Place& p, const Value& v, const ir::Node& at);
  Value byteOf(State& st, const Value& whole, const Place& p);
  bool fitsByte(const State& st, const Value& v, const Place& p, const ir::Node* at) const;
  // --- input put together from bytes (taint.cpp) ---------------------------
  /// `v` was just read at `at` from `region`.
  void noteParsed(State& st, const Value& v, RegionId region, const ir::Type* type,
                  const ir::Node* at);
  /// The bytes a call copies into one number are bytes of a buffer the function
  /// was given: where they are named, else null.
  const ir::Node* numberFromBytes(const ir::Node* call, const std::vector<Value>& args, int dst,
                                  int src);
  /// `out` is `a op b`: a wider number made of the bytes of a buffer is input.
  void taintAssembled(State& st, const std::string& op, const Value& a, const Value& b,
                      const Value& out);
  void store(State& st, const Place& p, Value v);
  void escape(State& st, const Value& v);
  void escapeRegion(State& st, RegionId region);
  void escapeContents(State& st, RegionId region);
  void escapeAll(State& st, std::vector<Value> values, std::vector<RegionId> regions);
  /// `hidden`: the code is a function of this unit that was not explored, so
  /// it may write the unit's own statics too.
  void clobber(State& st, bool hidden = false);
  bool keptByOthers(RegionId region) const;
  /// Nothing was ever written to `region`.
  bool unwritten(const State& st, RegionId region) const;
  void havoc(State& st, RegionId region);
  void overwrite(State& st, RegionId region);
  /// `v` was passed to code that is not looked into.
  void noteHanded(State& st, const Value& v, bool unseen);
  /// av_freep(&p): releases what `address` points at and stores null there.
  void releasePointee(State& st, const Value& address, Family family, const ir::Node* node,
                      const ir::Node* expr);
  /// Returns false when the path ends here (certain null dereference).
  bool deref(State& st, const Value& pointer, const ir::Node* node, const ir::Node* expr,
             bool byCall = false);
  void release(State& st, const Value& pointer, Family family, const ir::Node* node,
               const ir::Node* expr);
  Value allocate(State& st, const ir::Node* site, Family family, bool nonNull);
  /// CWE of releasing `pointer`, 0 when it may well be what an allocator returned.
  int misplaced(const State& st, const Value& pointer, RegionId target) const;
  void releaseNamed(State& st, const Value& pointer, const ir::Node* node, const ir::Node* expr);
  /// `x = realloc(x, n)`: remember that the only copy of the old pointer is gone.
  void noteReallocOverwrite(State& st, const Place& p, const Value& v, const ir::Node* lhs,
                            const ir::Node* rhs, const ir::Node* node);
  /// Reports blocks a failed reallocation lost; returns their regions.
  std::vector<RegionId> lostByRealloc(const State& st, ExitKind kind, const ir::Node* node);
  void forgetRegionReferences(State& st, RegionId region);
  void noteExtent(RegionId array, const ir::Type* type);
  void noteSize(State& st, const Value& block, const Value& count, const Value& element);

  // --- taint (taint.cpp) ----------------------------------------------------
  std::optional<Taint> valueTaint(const State& st, const Value& v, int depth = 0) const;
  const Taint* regionTaint(const State& st, RegionId region) const;
  std::optional<Taint> textTaint(const State& st, const Value& pointer, int depth = 0) const;
  Value unmoved(Value v) const;
  RegionId textRegion(const Value& pointer);
  std::uint32_t capacityOf(const Value& pointer);
  void taintText(State& st, const Value& pointer, const Taint& taint);
  void untaintText(State& st, const Value& pointer);
  void checkedPlace(State& st, RegionId region, std::uint16_t flags);
  void markText(State& st, const Value& pointer, std::uint16_t flags);
  void markValue(State& st, const Value& v, std::uint16_t flags, int depth);
  void taintEntry(State& st);
  void taintRead(State& st, RegionId region, const Value& v, const ir::Type* type);
  void taintWrite(State& st, const Place& p, const Value& v);
  void taintInit(State& st, RegionId region, const Value& v);
  void taintZero(State& st, const Value& v, const ir::Node* n);
  void taintBuilt(State& st, const Value& object, const std::vector<Value>& parts);
  /// What is known of the members of a record, by their way down from it.
  std::vector<std::pair<std::vector<RegionId>, Taint>> memberTaint(const State& st,
                                                                   RegionId record) const;
  void checkedText(State& st, const Value& x, const Value& other, bool equal);
  Value divisorOfConstant(Value v) const;
  void taintChecked(State& st, CmpOp op, const Value& a, const Value& b, bool truth);
  /// `self`: the object of a member function call, when known.
  TaintPlan taintBefore(const State& st, const ir::Node* call, const ir::Node* callee,
                        const std::string& name, const std::vector<Value>& args, RegionId self);
  /// A function without a body which reads: what its call brings in.
  bool readerBefore(TaintPlan& plan, const ir::Node* call, const ir::Node* callee,
                    const std::string& name, const std::vector<Value>& args);
  void taintAfter(State& st, const TaintPlan& plan, const Value& result);
  /// A library's question about text from outside ("is it listed", "does it
  /// hold a slash"): the answer is a value of its own, and what a condition
  /// later shows of it is told of the text (checkedText).
  std::optional<Value> testOfInput(State& st, const ir::Node* call, const ir::Node* callee,
                                   const std::string& name, const std::vector<Value>& args,
                                   RegionId self);
  /// The length `v` of a text is zero: nothing of it came from outside.
  void emptied(State& st, Value v);
  /// The same for `==` and `!=` of class types, `it != set.end()` included.
  void testOfOperator(State& st, const std::string& name, const std::vector<Value>& values,
                      const Value& result);
  /// The object `name` or `name.method()` is about.
  RegionId namedObject(const State& st, const ir::Node* expr, RegionId self);
  /// Drop what tests showed of single characters of an input text. Inside a
  /// callee, ways through a loop which differ only there are one: they would
  /// spend the states it is allowed, and the call would be given up with the
  /// checks it makes.
  void forgetCharacters(State& st) const;
  /// `v` is one of the characters of the text in `from`.
  void characterOf(State& st, RegionId from, const Value& v);
  /// `for (char c : text)`: a character of the text.
  void taintElement(State& st, const ir::Node* var);
  void taintOperator(State& st, const ir::Node* n, const std::string& name,
                     const std::vector<const ir::Node*>& operands, const std::vector<Value>& values,
                     const Value& result);

  /// `pointer op amount`, where `step` is the size of what it points to.
  Value offsetPointer(State& st, const std::string& op, const Value& pointer, const Value& amount,
                      long long step);

  // --- strings (strings.cpp) ------------------------------------------------
  /// The character object a write goes to, as it was before the write.
  struct StringTarget {
    RegionId object = 0;
    long long index = 0; ///< -1: unknown
    bool scalar = false;
    std::optional<StringFact> before;
  };
  struct StringEffect {
    RegionId object = 0;
    std::optional<StringFact> fact;
  };
  /// Read-only view of `st`, for what engine/buffers.h asks.
  const Context& query(const State& st);
  StringTarget stringTarget(const State& st, const Place& p) const;
  void noteStore(State& st, const StringTarget& target, const Place& p, const Value& v);
  void forgetStrings(State& st, RegionId region);
  /// What a library call leaves in its destination (computed before it runs).
  std::optional<StringEffect> stringEffect(State& st, const std::string& name, const ir::Node* call,
                                           const std::vector<Value>& args);
  void apply(State& st, const std::optional<StringEffect>& effect);
  Value stringLength(State& st, const ir::Node* call, const ir::Node* argument,
                     const Value& pointer, long long width);
  void noteDuplicate(State& st, const Value& block, const ir::Node* argument, const Value& source,
                     long long width);

  // --- reports (trace.cpp) --------------------------------------------------
  void record(State& st, PathEvent e);
  void report(const State& st, size_t checker, Context::Report r);
  const ir::Node* functionOf(const ir::Node* n);
  const char* allocationKind(const State& st, RegionId region) const {
    const Object* o = st.objects.find(region);
    return o && isResource(o->family) ? "acquire" : "alloc";
  }
  std::vector<analysis::DefectEvent> trace(const State& st, const Context::Report& r);
  void declRefs(const ir::Node* n, std::vector<int>& out) const;
  std::string nameOf(int decl) const;
  const ir::Node* parentOf(const ir::Node* n);

  template <class Event>
  void emit(const State& st, void (Hooks::*hook)(Context&, const Event&), const Event& e) {
    if (quiet_)
      return;
    for (size_t i = 0; i < hooks_.size(); ++i) {
      context_.state_ = &st;
      context_.checker_ = i;
      (hooks_[i]->*hook)(context_, e);
    }
  }

  const midend::Cfg& cfg_;
  const ir::Node& fn_;
  std::vector<Hooks*> hooks_;
  RunOptions options_;
  std::shared_ptr<Universe> universe_;
  Universe& u_;
  Context context_;
  RunResult result_;
  bool truncated_ = false;
  bool stopped_ = false;
  bool quiet_ = false;             ///< evaluating an initializer: no hooks
  bool inCondition_ = false;       ///< a ConditionSummary is being delivered
  const ir::Node* loop_ = nullptr; ///< loop whose condition is being evaluated
  /// That loop has not run yet: leaving it here says little about its limit
  /// (`for (i = 0; i < n; i++) ...; a[n - 1]`), so it is no evidence.
  bool unentered_ = false;
  NodeSet written_; ///< subscripts, `*p` and `p->m` that are stored to

  /// A condition seen more than once: what it reads, and the `if`s of it.
  struct Watched {
    std::set<int> decls, members;
  };
  std::vector<Watched> watched_;
  struct Outcome {
    int id = 0;
    bool negated = false;
  };
  std::map<const ir::Node*, Outcome> watchedIfs_;
  std::map<std::string, int> watchedKeys_;
  std::map<const ir::Node*, const ir::Node*> enumOf_; ///< enumerator → enumeration

  // Activations.
  Frame* frame_ = nullptr;
  size_t inlineSteps_ = 0; ///< steps taken in callees
  std::map<const midend::Cfg*, std::unique_ptr<Shape>> shapes_;
  std::map<const ir::Node*, std::unique_ptr<midend::Cfg>> cfgs_;      ///< without a Program
  std::map<const ir::Node*, std::set<int>> own_;                      ///< per explored function
  std::map<const ir::Node*, std::vector<const ir::Node*>> skippable_; ///< see declareSkippable()
  std::set<const ir::Node*> gaveUp_;                                  ///< too costly to explore
  std::unordered_map<RegionId, std::string> created_;                 ///< object → its class
  std::map<const ir::Node*, std::vector<const ir::Node*>> scoped_;    ///< see scopedObjects()
  /// Symbols a callee read from memory it did not write: the depth it was at.
  std::unordered_map<SymId, int> inputs_;
  /// Characters of unknown position that were read: symbol → the pointer's.
  std::unordered_map<SymId, SymId> readThrough_;
  /// Bytes read from memory the function was given: symbol → where.
  std::unordered_map<SymId, const ir::Node*> parsed_;
  /// Numbers put together from such bytes: how wide, and where.
  struct Assembly {
    int bits = 0;
    const ir::Node* at = nullptr;
  };
  std::unordered_map<SymId, Assembly> assembled_;
  std::vector<const ir::Node*> explored_; ///< functions whose parents_ may be needed
  size_t parented_ = 0;                   ///< of explored_

  // Declarations of the explored functions; declIds are unique in the unit.
  std::set<int> locals_;                  ///< automatic variables and parameters
  std::map<int, const ir::Node*> ranges_; ///< range-for variable → its range
  std::set<const ir::Node*> walked_;      ///< the ranges themselves
  std::map<int, std::string> names_;      ///< declId → name
  std::map<int, const ir::Node*> decls_;  ///< declId → Var / ParmVar
  std::set<int> addressTaken_;
  std::set<int> measured_;               ///< variables given the length of a string
  std::map<int, std::string> fields_;    ///< declId → member name
  std::map<int, RegionId> references_;   ///< reference variable → object
  std::map<const ir::Node*, int> sites_; ///< allocation site → token number
  int heapSites_ = 0, resourceSites_ = 0;
  std::map<RegionId, std::string> tokens_;

  std::vector<PathEvent> events_;
  std::map<const ir::Node*, ConditionLog> conditions_;
  /// Reports of one checker, keyed by (sink, cause) node ids.
  std::vector<std::map<std::pair<int, int>, size_t>> reported_;
  std::unordered_map<const ir::Node*, const ir::Node*> parents_;
};

} // namespace kagami::engine
