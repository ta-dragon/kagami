// KAGAMI — fuzz input generator (grammar-based C/C++).
//
// Produces syntactically-plausible (often semantically-broken, that's fine —
// KeepGoing mode) C or C++ programs from a weighted grammar. Used by the
// fuzz harness supervisor to create fresh inputs. See docs/impl/0002.

#pragma once

#include <random>
#include <string>
#include <utility>
#include <vector>

namespace kagami::fuzz {

enum class Lang { C, Cxx };

class Generator {
 public:
  Generator(std::mt19937_64& rng, Lang lang, int budgetBytes = 80000);

  std::string program();

 private:
  std::mt19937_64& rng_;
  Lang lang_;
  int budget_;
  int bytes_ = 0;

  // --- rng helpers ---
  int ri(int n); // [0, n)
  bool chance(int pct);
  template <typename T> const T& pick(const std::vector<T>& v) {
    return v[ri(static_cast<int>(v.size()))];
  }

  // --- pools ---
  std::vector<std::string> ids_;     ///< expression-visible identifiers
  std::vector<std::string> funcs_;   ///< callable function names
  std::vector<std::string> records_; ///< struct/class names
  std::vector<std::string> enums_;
  std::vector<std::string> typedefs_;
  std::vector<std::string> globals_;
  std::vector<std::string> labels_;  ///< labels emitted so far (goto targets)
  std::vector<std::string> pending_; ///< forward-goto labels to emit at fn end
  std::vector<std::pair<std::string, std::string>> scope_; ///< (name, typeSpelling) locals

  int idCounter_ = 0;
  std::string newId(const char* prefix) {
    return std::string(prefix) + std::to_string(idCounter_++);
  }

  // --- output ---
  std::string out_;
  int indent_ = 0;
  bool overBudget() const { return bytes_ > budget_; }
  void line(const std::string& s);
  void raw(const std::string& s);
  void ind();

  // --- types ---
  std::string randBaseType();
  std::string randType();

  // --- program parts ---
  void emitEnum();
  void emitRecord(bool withMethods);
  void emitUnion();
  void emitTypedef();
  void emitGlobal();
  void emitFuncPtrTypedef(); // C
  void emitVariadic();       // C
  void emitTemplate();       // C++
  void emitFunction();

  // --- statements ---
  void stmt(int depth);
  void block(int depth);
  void declStmt(int depth);
  void ifStmt(int depth);
  void whileStmt(int depth);
  void doStmt(int depth);
  void forStmt(int depth);
  void switchStmt(int depth);
  void returnStmt(int depth);
  void gotoOrLabel();
  void exprStmt(int depth);

  // --- expressions ---
  std::string expr(int depth);
  std::string literal();
  std::string ident();
  std::string binaryExpr(int depth);
  std::string unaryExpr(int depth);
  std::string assignExpr(int depth);
  std::string condExpr(int depth);
  std::string callExpr(int depth);
  std::string memberExpr(int depth);
  std::string indexExpr(int depth);
  std::string castExpr(int depth);
  std::string sizeofExpr(int depth);
  std::string commaExpr(int depth);
  std::string postIncDec();
};

} // namespace kagami::fuzz