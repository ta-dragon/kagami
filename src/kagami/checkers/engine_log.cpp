// src/kagami/checkers/engine_log.cpp

#include "checkers/engine_log.h"

#include "checkers/buffer_access.h"
#include "core/json_reader.h"
#include "engine/bounds.h"
#include "engine/program.h"

#include <map>
#include <mutex>
#include <ostream>
#include <set>
#include <string>

namespace kagami::checkers {

namespace {

using K = ir::Node::Kind;

const ir::Node* unwrap(const ir::Node* n) {
  while (n && (n->kind == K::ParenExpr || n->kind == K::Unexposed || n->kind == K::Cast) &&
         !n->kids.empty())
    n = n->kids.back();
  return n;
}

/// What kind of expression a pointer or an index is taken from.
const char* originOf(const ir::Node* n) {
  n = unwrap(n);
  if (!n)
    return "other";
  switch (n->kind) {
  case K::MemberRef:
    return "member";
  case K::DeclRef:
    return "variable";
  case K::ArraySubscript:
    return "element";
  case K::Call:
    return "call";
  case K::Unary:
    return n->opSpelling == "*" ? "pointee" : "arithmetic";
  case K::Binary:
    return "arithmetic";
  case K::IntegerLiteral:
    return "constant";
  default:
    return "other";
  }
}

class Log final : public analysis::FunctionObserver {
 public:
  Log(std::ostream& out, std::shared_ptr<std::mutex> lock) : out_(out), lock_(std::move(lock)) {}

  void onIndex(engine::Context& c, const engine::IndexEvent& e) override {
    if (e.access)
      accesses(c, e.node, accessesOf(c, e), "index");
  }
  void onDeref(engine::Context& c, const engine::DerefEvent& e) override {
    const engine::Nullness n = c.nullness(e.pointer);
    note(e.node, std::string("null:") + (n == engine::Nullness::NonNull ? "no"
                                         : n == engine::Nullness::Null  ? "yes"
                                                                        : "unknown"));
    // `p->m` needs one whole object: its size is no question of the buffer.
    if (!e.byCall && e.node && e.node->kind == K::Unary)
      accesses(c, e.node, accessesOf(c, e), "deref");
  }
  void onCall(engine::Context& c, const engine::CallEvent& e) override {
    const auto list = accessesOf(c, e);
    if (list.empty())
      note(e.node, "call:" + e.name);
    else
      accesses(c, e.node, list, "library");
  }
  void onDivide(engine::Context& c, const engine::DivideEvent& e) override {
    const engine::Bounds b = engine::boundsOf(c, e.divisor);
    note(e.node, std::string("divide:") + (b.lo || b.hi ? "bounded" : "unknown") +
                     (c.taintOf(e.divisor) ? ":input" : ""));
  }
  void onRelease(engine::Context&, const engine::ReleaseEvent& e) override {
    note(e.node, e.target ? "release:known" : "release:unknown");
  }
  void onOperator(engine::Context& c, const engine::OperatorEvent& e) override {
    if (e.node && (c.taintOf(e.lhs) || c.taintOf(e.rhs)))
      note(e.node, "operator:input");
    else
      note(e.node, "operator");
  }

  void finish(const ir::Node& fn, const engine::RunResult* run, bool incomplete) override {
    if (!engine::hasBody(fn))
      return;
    std::string line = "{\"function\":" + core::jsonQuote(fn.name) +
                       ",\"file\":" + core::jsonQuote(fn.loc.file) +
                       ",\"line\":" + std::to_string(fn.loc.line);
    line += std::string(",\"incomplete\":") + (incomplete ? "true" : "false");
    line += std::string(",\"explored\":") + (run ? "true" : "false");
    if (run)
      line += std::string(",\"truncated\":") + (run->truncated ? "true" : "false") +
              ",\"steps\":" + std::to_string(run->steps);
    line += ",\"lines\":{";
    bool first = true;
    for (const auto& [at, what] : notes_) {
      if (at.first != fn.loc.file)
        continue; // in a callee from a header
      line += std::string(first ? "" : ",") + "\"" + std::to_string(at.second) + "\":[";
      first = false;
      bool one = true;
      for (const std::string& w : what) {
        line += (one ? "" : ",") + core::jsonQuote(w);
        one = false;
      }
      line += "]";
    }
    line += "}}\n";
    notes_.clear();
    const std::lock_guard<std::mutex> hold(*lock_);
    out_ << line;
  }

 private:
  void note(const ir::Node* at, std::string what) {
    if (at)
      notes_[{at->loc.file, at->loc.line}].insert(std::move(what));
  }

  void accesses(const engine::Context& c, const ir::Node* at, const std::vector<BufferAccess>& list,
                const char* kind) {
    const std::string prefix = std::string(kind) + ":";
    if (list.empty())
      note(at, prefix + "not-judged");
    for (const BufferAccess& a : list) {
      if (!a.memory.sized) {
        note(at, prefix + "size-unknown:" + originOf(a.pointer));
        continue;
      }
      // A term is a known place only when the size depends on the same unknown.
      const bool place = a.start.hi || engine::difference(a.at, a.memory.bytes);
      const bool length = a.length.hi || a.bytes;
      const std::string input = c.taintOf(a.amount) ? ":input" : "";
      note(at, prefix + (!place    ? "position-unknown" + input
                         : !length ? "length-unknown" + input
                                   : std::string("judged")));
    }
  }

  std::ostream& out_;
  std::shared_ptr<std::mutex> lock_;
  std::map<std::pair<std::string, unsigned>, std::set<std::string>> notes_;
};

} // namespace

analysis::ObserverFactory engineLog(std::ostream& out) {
  return [&out, lock = std::make_shared<std::mutex>()] {
    return std::unique_ptr<analysis::FunctionObserver>(new Log(out, lock));
  };
}

} // namespace kagami::checkers
