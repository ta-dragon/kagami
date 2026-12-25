// KAGAMI — fuzz input generator implementation. See fuzz_gen.h.

#include "fuzz_gen.h"

namespace kagami::fuzz {
namespace {

const std::vector<std::string> kBuiltinC = {"int",           "unsigned int", "long",
                                            "unsigned long", "short",        "char",
                                            "unsigned char", "float",        "double"};
const std::vector<std::string> kBuiltinCxx = {
    "int",       "unsigned int",       "long",       "unsigned long", "short",
    "char",      "unsigned char",      "float",      "double",        "bool",
    "long long", "unsigned long long", "signed char"};

const std::vector<std::string> kBinOps = {"+", "-", "*", "/",  "%",  "<<", ">>", "&",  "|",
                                          "^", "<", ">", "<=", ">=", "==", "!=", "&&", "||"};
const std::vector<std::string> kUnOps = {"-", "!", "~", "*", "&"};
const std::vector<std::string> kAssignOps = {
    "=", "+=", "-=", "*=", "/=", "<<=", ">>=", "&=", "|=", "^="};
const std::vector<std::string> kCompoundOps = {
    "+=", "-=", "*=", "/=", "&=", "|=", "^=", "<<=", ">>="};
const std::vector<std::string> kIntLits = {"0",    "1",  "2",  "7",          "42", "255",
                                           "0xFF", "1u", "1L", "0x7FFFFFFF", "3",  "1024"};
const std::vector<std::string> kFloatLits = {"0.0", "1.5", "3.14", "2.718", "1e3", "0.5f"};
const std::vector<std::string> kCharLits = {"'a'", "'\\0'", "'\\n'", "'Z'", "'\\''"};
const std::vector<std::string> kStrLits = {"\"hello\"", "\"\"", "\"a b c\"", "\"%s\\n\""};
const std::vector<std::string> kCxxCasts = {"static_cast", "reinterpret_cast", "const_cast"};
const std::vector<std::string> kQualifiers = {"inline ", "static ", "constexpr "};

} // namespace

Generator::Generator(std::mt19937_64& rng, Lang lang, int budgetBytes)
    : rng_(rng), lang_(lang), budget_(budgetBytes) {}

int Generator::ri(int n) {
  if (n <= 1)
    return 0;
  return static_cast<int>(std::uniform_int_distribution<int>(0, n - 1)(rng_));
}

bool Generator::chance(int pct) { return ri(100) < pct; }

void Generator::ind() {
  if (indent_ < 0)
    indent_ = 0; // defensive: never emit a huge append
  out_.append(static_cast<size_t>(indent_) * 2, ' ');
}

void Generator::line(const std::string& s) {
  ind();
  out_ += s;
  out_ += '\n';
  bytes_ += static_cast<int>(s.size()) + 3;
}

void Generator::raw(const std::string& s) {
  out_ += s;
  bytes_ += static_cast<int>(s.size());
}

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

std::string Generator::randBaseType() {
  const bool cxx = lang_ == Lang::Cxx;
  const std::vector<std::string>& table = cxx ? kBuiltinCxx : kBuiltinC;
  std::string t = pick(table);
  // Custom types: records / enums / typedefs.
  std::vector<std::string> custom;
  for (const std::string& s : records_)
    custom.push_back(s);
  for (const std::string& s : enums_)
    custom.push_back(s);
  for (const std::string& s : typedefs_)
    custom.push_back(s);
  if (!custom.empty() && chance(35))
    t = pick(custom);
  return t;
}

std::string Generator::randType() {
  std::string t = randBaseType();
  int roll = ri(100);
  if (roll < 8)
    return "const " + t;
  if (roll < 22)
    return t + "*";
  if (roll < 28) {
    int dims = 1 + ri(2);
    std::string a = t;
    for (int i = 0; i < dims; ++i)
      a += "[" + std::to_string(1 << ri(4)) + "]";
    return a;
  }
  return t;
}

// ---------------------------------------------------------------------------
// Top-level declarations
// ---------------------------------------------------------------------------

void Generator::emitEnum() {
  std::string name = newId("E");
  enums_.push_back(name);
  int n = 2 + ri(4);
  if (lang_ == Lang::Cxx && chance(30)) {
    line("enum class " + name + " {");
    indent_++;
    for (int i = 0; i < n; ++i)
      line("V" + std::to_string(i) + " = 1 << " + std::to_string(i) + ",");
    indent_--;
    line("};");
  } else {
    line("enum " + name + " {");
    indent_++;
    for (int i = 0; i < n; ++i)
      line("V" + std::to_string(i) + (chance(40) ? " = " + std::to_string(ri(64)) : "") + ",");
    indent_--;
    line("};");
  }
}

void Generator::emitRecord(bool withMethods) {
  std::string name = newId("S");
  bool cxxClass = lang_ == Lang::Cxx && chance(60);
  std::string kw = cxxClass ? "class" : "struct";
  std::string base;
  if (lang_ == Lang::Cxx && withMethods && records_.size() > 1 && chance(25))
    base = " : public " + records_[records_.size() - 2]; // inherit from an earlier record
  records_.push_back(name);

  std::vector<std::string> fieldNames;
  int fields = 1 + ri(4);
  std::string head = kw + " " + name + base + " {";
  line(head);
  indent_++;
  for (int i = 0; i < fields; ++i) {
    std::string fname = "m" + std::to_string(i);
    fieldNames.push_back(fname);
    line(randType() + " " + fname + (chance(20) ? " : " + std::to_string(1 + ri(7)) : "") + ";");
  }
  if (lang_ == Lang::Cxx && withMethods) {
    if (chance(35)) {
      // Constructor: params p0..pk, mem-init from fields.
      std::string params, inits;
      int k = 0;
      for (size_t i = 0; i < fieldNames.size(); ++i) {
        if (!chance(60))
          continue;
        std::string p = "p" + std::to_string(k);
        if (!params.empty())
          params += ", ";
        params += randType() + " " + p;
        if (!inits.empty())
          inits += ", ";
        inits += fieldNames[i] + "(" + p + ")";
        ++k;
      }
      line(name + "(" + params + ")" + (inits.empty() ? "" : " : " + inits) + " {");
      indent_++;
      if (chance(50))
        line(pick(kIntLits) + ";");
      indent_--;
      line("}");
    }
    int methods = 1 + ri(2);
    for (int i = 0; i < methods; ++i) {
      std::string mname = newId("f");
      std::string virt = chance(25) ? "virtual " : "";
      std::string ret = chance(50) ? randType() : "void";
      std::string param = chance(30) ? randType() + " q" + std::to_string(ri(99)) : std::string();
      line(virt + ret + " " + mname + "(" + param + ")" +
           (virt.empty() && chance(20) ? " const" : "") + " {");
      indent_++;
      if (chance(70))
        line("return" + (ret == "void" ? std::string() : " " + expr(1)) + ";");
      else
        stmt(1);
      indent_--;
      line("}");
    }
  }
  indent_--;
  line("};");
}

void Generator::emitUnion() {
  std::string name = newId("U");
  line("union " + name + " {");
  indent_++;
  int n = 2 + ri(3);
  for (int i = 0; i < n; ++i)
    line(randType() + " u" + std::to_string(i) + ";");
  indent_--;
  line("};");
}

void Generator::emitTypedef() {
  std::string name = newId("T");
  int roll = ri(100);
  if (lang_ == Lang::C && roll < 15) {
    line("typedef " + randType() + " (*" + name + "Fn)(" + randType() + ", " + randType() + ");");
  } else if (roll < 30) {
    line("typedef struct " + name + " {");
    indent_++;
    line(randType() + " a;");
    line(randType() + " b;");
    indent_--;
    line("} " + name + ";");
    records_.push_back(name);
    typedefs_.push_back(name);
  } else {
    line("typedef " + randType() + " " + name + ";");
    typedefs_.push_back(name);
  }
}

void Generator::emitGlobal() {
  std::string name = newId("g");
  globals_.push_back(name);
  int roll = ri(100);
  if (roll < 20)
    line("static " + randType() + " " + name + " = " + literal() + ";");
  else if (roll < 35)
    line(randType() + " " + name + "[1 + " + std::to_string(ri(8)) + "] = { " + literal() + " };");
  else if (roll < 45)
    line(randType() + " *" + name + ";");
  else
    line(randType() + " " + name + " = " + literal() + ";");
}

void Generator::emitFuncPtrTypedef() {
  std::string name = newId("FP");
  line("typedef " + randType() + " (*" + name + ")(" + randType() + ");");
  line(name + " " + newId("g") + ";");
}

void Generator::emitVariadic() {
  std::string name = newId("vlog");
  funcs_.push_back(name);
  line("void " + name + "(const char* fmt, ...) {");
  indent_++;
  line("(void)fmt;");
  indent_--;
  line("}");
}

void Generator::emitTemplate() {
  std::string name = newId("tmx");
  funcs_.push_back(name);
  line("template<class T> T " + name + "(T a, T b) {");
  indent_++;
  line("return a > b ? a : b;");
  indent_--;
  line("}");
  // A call site so the instantiation is exercised.
  if (!globals_.empty())
    line(randType() + " tc" + std::to_string(ri(1000)) + " = " + name + "(" + literal() + ", " +
         literal() + ");");
}

void Generator::emitFunction() {
  std::string name = newId("f");
  funcs_.push_back(name);

  std::string ret = chance(15) ? "void" : randType();
  int nparams = ri(5);
  std::string params;
  std::vector<std::pair<std::string, std::string>> savedScope = scope_;
  for (int i = 0; i < nparams; ++i) {
    std::string pt = randType();
    std::string pn = "p" + std::to_string(i);
    if (!params.empty())
      params += ", ";
    params += pt + " " + pn;
    scope_.push_back({pn, pt});
    ids_.push_back(pn);
  }
  std::string qualifiers;
  if (lang_ == Lang::Cxx && chance(20))
    qualifiers = pick(kQualifiers);

  line(qualifiers + ret + " " + name + "(" + (params.empty() && chance(20) ? "void" : params) +
       ")" + (lang_ == Lang::Cxx && chance(10) ? " const" : "") + " {");
  indent_++;

  labels_.clear();
  pending_.clear();

  int nstmts = 1 + ri(10);
  for (int i = 0; i < nstmts && !overBudget(); ++i)
    stmt(ri(3));

  // Forward-goto labels get emitted here.
  for (const std::string& lab : pending_) {
    line(lab + ": ;");
    labels_.push_back(lab);
  }
  pending_.clear();

  indent_--;
  line("}");
  scope_ = savedScope;
}

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

void Generator::block(int depth) {
  line("{");
  indent_++;
  int n = 1 + ri(4);
  for (int i = 0; i < n && !overBudget(); ++i)
    stmt(depth + 1);
  indent_--;
  line("}");
}

void Generator::declStmt(int depth) {
  (void)depth;
  std::string t = randType();
  std::string name = newId("v");
  int roll = ri(100);
  if (roll < 15 && !overBudget())
    line("static " + t + " " + name + " = " + literal() + ";");
  else if (roll < 30)
    line(t + " " + name + " = " + expr(1) + ";");
  else if (roll < 38)
    line(t + " " + name + "[] = { " + literal() + ", " + literal() + " };");
  else
    line(t + " " + name + ";");
  scope_.push_back({name, t});
  ids_.push_back(name);
}

void Generator::ifStmt(int depth) {
  line("if (" + expr(depth + 1) + ")");
  indent_++;
  stmt(depth + 1);
  indent_--;
  int roll = ri(100);
  if (roll < 30) {
    line("else");
    indent_++;
    stmt(depth + 1);
    indent_--;
  } else if (roll < 50) {
    line("else if (" + expr(depth + 1) + ")");
    indent_++;
    stmt(depth + 1);
    indent_--;
  }
}

void Generator::whileStmt(int depth) {
  line("while (" + expr(depth + 1) + ")");
  indent_++;
  stmt(depth + 1);
  indent_--;
}

void Generator::doStmt(int depth) {
  line("do");
  indent_++;
  stmt(depth + 1);
  indent_--;
  line("while (" + expr(depth + 1) + ");");
}

void Generator::forStmt(int depth) {
  std::string init, cond, inc;
  int roll = ri(100);
  if (roll < 40) {
    std::string t = randType();
    std::string v = newId("i");
    init = t + " " + v + " = " + literal();
    scope_.push_back({v, t});
    ids_.push_back(v);
    cond = v + " " + (chance(50) ? "<" : "!=") + " " + std::to_string(2 + ri(20));
    inc = v + (chance(50) ? "++" : " += 1");
  } else if (roll < 55) {
    init = ";";
    cond = expr(depth + 1);
    inc = ident() + "++";
  }
  line("for (" + init + "; " + cond + "; " + inc + ")");
  indent_++;
  stmt(depth + 1);
  indent_--;
}

void Generator::switchStmt(int depth) {
  line("switch (" + expr(depth + 1) + ") {");
  indent_++;
  int ncases = 1 + ri(5);
  for (int i = 0; i < ncases && !overBudget(); ++i) {
    line(chance(70) ? "case " + std::to_string(ri(8)) + ":" : "default:");
    indent_++;
    // Empty segments (fallthrough) are common.
    int nstmts = chance(45) ? 0 : 1 + ri(2);
    for (int j = 0; j < nstmts; ++j)
      stmt(depth + 1);
    if (nstmts > 0 && chance(65))
      line("break;");
    indent_--;
  }
  indent_--;
  line("}");
}

void Generator::returnStmt(int depth) {
  if (chance(70))
    line("return " + expr(depth + 1) + ";");
  else
    line("return;");
}

void Generator::gotoOrLabel() {
  // Targets: labels emitted so far + forward labels to be emitted at fn end.
  std::vector<std::string> targets;
  for (const std::string& s : labels_)
    targets.push_back(s);
  for (const std::string& s : pending_)
    targets.push_back(s);
  if (targets.empty() || chance(40)) {
    std::string lab = newId("L");
    line(lab + ":");
    indent_++;
    stmt(1);
    indent_--;
    labels_.push_back(lab);
    return;
  }
  std::string target = pick(targets);
  bool known = false;
  for (const std::string& s : labels_)
    if (s == target)
      known = true;
  if (!known)
    pending_.push_back(target); // emitted at function end
  line("goto " + target + ";");
}

void Generator::exprStmt(int depth) { line(expr(depth) + ";"); }

void Generator::stmt(int depth) {
  if (overBudget()) {
    line(expr(0) + ";");
    return;
  }
  int roll = ri(100);
  if (roll < 20) {
    declStmt(depth);
  } else if (roll < 32) {
    exprStmt(depth);
  } else if (roll < 42) {
    ifStmt(depth);
  } else if (roll < 48) {
    whileStmt(depth);
  } else if (roll < 52) {
    doStmt(depth);
  } else if (roll < 58) {
    forStmt(depth);
  } else if (roll < 66) {
    switchStmt(depth);
  } else if (roll < 74) {
    block(depth);
  } else if (roll < 82) {
    returnStmt(depth);
  } else if (roll < 88) {
    gotoOrLabel();
  } else if (roll < 92) {
    // break/continue — only meaningful in loops; emit anyway (error recovery).
    line(chance(50) ? "break;" : "continue;");
  } else if (roll < 96) {
    line(";");
  } else {
    // Compound assignment to an existing scalar local.
    std::string target;
    for (auto it = scope_.rbegin(); it != scope_.rend(); ++it) {
      if (it->second.find('*') == std::string::npos && it->second.find('[') == std::string::npos) {
        target = it->first;
        break;
      }
    }
    if (target.empty())
      target = ident();
    line(target + " " + pick(kCompoundOps) + " " + expr(depth + 1) + ";");
  }
}

// ---------------------------------------------------------------------------
// Expressions
// ---------------------------------------------------------------------------

std::string Generator::literal() {
  int roll = ri(100);
  if (roll < 40)
    return pick(kIntLits);
  if (roll < 55)
    return pick(kFloatLits);
  if (roll < 65)
    return pick(kCharLits);
  if (roll < 75)
    return pick(kStrLits);
  if (lang_ == Lang::Cxx && roll < 82)
    return chance(50) ? "true" : "false";
  if (lang_ == Lang::Cxx)
    return "nullptr";
  return "0"; // NULL needs <stddef.h>; plain 0 keeps programs header-free.
}

std::string Generator::ident() {
  if (ids_.empty())
    return "0";
  return pick(ids_);
}

std::string Generator::binaryExpr(int depth) {
  std::string op = pick(kBinOps);
  int d = depth - 1 > 0 ? depth - 1 : 0;
  std::string l = expr(d);
  std::string r = expr(d);
  if (chance(15))
    r = expr(depth + 2); // deliberately deep operand
  std::string s = l + " " + op + " " + r;
  if (chance(25))
    s = "(" + s + ")";
  return s;
}

std::string Generator::unaryExpr(int depth) {
  std::string op = pick(kUnOps);
  if (op == "*" || op == "&")
    return op + ident();
  return op + "(" + expr(depth - 1 > 0 ? depth - 1 : 0) + ")";
}

std::string Generator::assignExpr(int depth) {
  std::string target = ident();
  // Prefer a record-typed local.
  for (auto it = scope_.rbegin(); it != scope_.rend(); ++it) {
    for (const std::string& r : records_) {
      if (it->second.find(r) != std::string::npos) {
        target = it->first;
        goto haveTarget;
      }
    }
  }
haveTarget:
  return target + " " + pick(kAssignOps) + " " + expr(depth - 1) +
         (chance(10) ? ", " + expr(depth - 1) : "");
}

std::string Generator::condExpr(int depth) {
  int d = depth - 1 > 0 ? depth - 1 : 0;
  return expr(d) + " ? " + expr(d) + " : " + expr(d);
}

std::string Generator::callExpr(int depth) {
  if (funcs_.empty())
    return ident();
  std::string fn = pick(funcs_);
  int nargs = ri(5);
  std::string args;
  int d = depth - 1 > 0 ? depth - 1 : 0;
  for (int i = 0; i < nargs; ++i) {
    if (!args.empty())
      args += ", ";
    args += expr(d);
  }
  return fn + "(" + args + ")";
}

std::string Generator::memberExpr(int depth) {
  (void)depth;
  // Base: prefer a record-typed local.
  std::string base;
  for (auto it = scope_.rbegin(); it != scope_.rend(); ++it) {
    for (const std::string& r : records_) {
      if (it->second.find(r) != std::string::npos) {
        base = it->first;
        break;
      }
    }
    if (!base.empty())
      break;
  }
  if (base.empty())
    base = globals_.empty() ? ident() : pick(globals_);
  std::string field = "m" + std::to_string(ri(8));
  int roll = ri(100);
  if (roll < 40)
    return base + "." + field;
  if (roll < 70)
    return base + "->" + field;
  if (roll < 85)
    return "(*" + base + ")." + field;
  return base + "." + field + ".m" + std::to_string(ri(4)); // chained
}

std::string Generator::indexExpr(int depth) {
  std::string base = ident();
  for (auto it = scope_.rbegin(); it != scope_.rend(); ++it) {
    if (it->second.find('[') != std::string::npos || it->second.find('*') != std::string::npos) {
      base = it->first;
      break;
    }
  }
  return base + "[" + expr(depth - 1 > 0 ? depth - 1 : 0) + "]";
}

std::string Generator::castExpr(int depth) {
  std::string t = randType();
  std::string e = expr(depth - 1 > 0 ? depth - 1 : 0);
  if (lang_ == Lang::Cxx && chance(25)) {
    std::string kind = pick(kCxxCasts);
    return kind + "<" + t + ">(" + e + ")";
  }
  return "(" + t + ")" + e;
}

std::string Generator::sizeofExpr(int depth) {
  if (chance(50))
    return "sizeof(" + randType() + ")";
  return "sizeof(" + expr(depth - 1 > 0 ? depth - 1 : 0) + ")";
}

std::string Generator::commaExpr(int depth) {
  int d = depth - 1 > 0 ? depth - 1 : 0;
  return expr(d) + ", " + expr(d);
}

std::string Generator::postIncDec() {
  std::string v = ident();
  int roll = ri(100);
  if (roll < 30)
    return v + "++";
  if (roll < 60)
    return v + "--";
  if (roll < 80)
    return "++" + v;
  return "--" + v;
}

std::string Generator::expr(int depth) {
  if (depth <= 0 || overBudget()) {
    if (ri(100) < 60)
      return literal();
    return ident();
  }
  int roll = ri(100);
  if (roll < 18)
    return literal();
  if (roll < 38)
    return ident();
  if (roll < 56)
    return binaryExpr(depth);
  if (roll < 63)
    return unaryExpr(depth);
  if (roll < 71)
    return assignExpr(depth);
  if (roll < 77)
    return condExpr(depth);
  if (roll < 85)
    return callExpr(depth);
  if (roll < 89)
    return memberExpr(depth);
  if (roll < 92)
    return indexExpr(depth);
  if (roll < 95)
    return castExpr(depth);
  if (roll < 97)
    return sizeofExpr(depth);
  if (roll < 99)
    return commaExpr(depth);
  return postIncDec();
}

// ---------------------------------------------------------------------------
// Program
// ---------------------------------------------------------------------------

std::string Generator::program() {
  const bool cxx = lang_ == Lang::Cxx;

  // Optional namespace wrapper (C++).
  bool wrapNs = cxx && chance(20);
  if (wrapNs) {
    line("namespace ns" + std::to_string(ri(100)) + " {");
    indent_++;
  }

  int nEnums = ri(3);
  for (int i = 0; i < nEnums && !overBudget(); ++i)
    emitEnum();
  int nRecords = 1 + ri(3);
  for (int i = 0; i < nRecords && !overBudget(); ++i)
    emitRecord(cxx && chance(60));
  if (chance(15))
    emitUnion();
  int nTypedefs = ri(3);
  for (int i = 0; i < nTypedefs && !overBudget(); ++i)
    emitTypedef();
  int nGlobals = ri(4);
  for (int i = 0; i < nGlobals && !overBudget(); ++i)
    emitGlobal();

  if (!cxx && chance(15))
    emitFuncPtrTypedef();
  if (!cxx && chance(12))
    emitVariadic();
  if (cxx && chance(22))
    emitTemplate();

  int nFuncs = 1 + ri(4);
  for (int i = 0; i < nFuncs && !overBudget(); ++i)
    emitFunction();

  if (wrapNs) {
    indent_--;
    line("} // namespace");
  }
  return out_;
}

} // namespace kagami::fuzz