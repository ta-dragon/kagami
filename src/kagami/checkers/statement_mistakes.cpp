// src/kagami/checkers/statement_mistakes.cpp
//
// Every report is visible in the text of one statement; nothing depends on
// which path runs. Code produced by macros is left alone.

#include "checkers/statement_mistakes.h"

#include "midend/int_type.h"

#include <cctype>
#include <climits>
#include <cstring>
#include <functional>
#include <set>
#include <tuple>

namespace kagami::checkers {

namespace {

using flow::K;

bool fromMacro(const flow::Function& fn, const ir::Node& n) {
  return fn.tu.macroSpellings.count(std::make_tuple(n.loc.file, n.loc.line, n.loc.col)) != 0;
}

/// `n` starts with the keyword as written.
bool startsWith(const flow::Function& fn, const ir::Node& n, const char* word) {
  return !fromMacro(fn, n) && fn.textAt(n, std::strlen(word)) == word;
}

/// The leading white space of the line of `n`, and whether `n` begins it.
std::string indentOf(const flow::Function& fn, const ir::Node& n, bool* begins = nullptr) {
  const std::string* s = fn.source();
  if (!s || n.loc.offset > s->size())
    return "";
  size_t line = n.loc.offset;
  while (line > 0 && (*s)[line - 1] != '\n')
    --line;
  size_t end = line;
  while (end < s->size() && ((*s)[end] == ' ' || (*s)[end] == '\t'))
    ++end;
  if (begins)
    *begins = end == n.loc.offset;
  return s->substr(line, end - line);
}

/// The `;` of an empty statement directly behind the `)` of a header.
bool strayedSemicolon(const flow::Function& fn, const ir::Node& empty) {
  const std::string* s = fn.source();
  if (!s || fromMacro(fn, empty) || fn.textAt(empty, 1) != ";")
    return false;
  size_t at = empty.loc.offset;
  while (at > 0 && ((*s)[at - 1] == ' ' || (*s)[at - 1] == '\t'))
    --at;
  if (at == 0 || (*s)[at - 1] != ')')
    return false;
  // That ')' closes the header itself, not an empty macro such as `LOG();`.
  int depth = 0;
  for (--at; at > 0; --at) {
    if ((*s)[at] == ')')
      ++depth;
    else if ((*s)[at] == '(' && --depth == 0)
      break;
  }
  while (at > 0 && std::isspace(static_cast<unsigned char>((*s)[at - 1])))
    --at;
  for (const char* word : {"if", "while", "for"}) {
    const size_t length = std::strlen(word);
    if (at >= length && s->compare(at - length, length, word) == 0 &&
        (at == length || !(std::isalnum(static_cast<unsigned char>((*s)[at - length - 1])) ||
                           (*s)[at - length - 1] == '_')))
      return true;
  }
  return false;
}

struct Header {
  const ir::Node* body = nullptr; ///< the controlled statement written last
  const char* keyword = nullptr;
  bool hasElse = false;
};

Header headerOf(const ir::Node& n) {
  Header h;
  if (n.kids.empty())
    return h;
  if (n.kind == K::While || n.kind == K::For) {
    h.body = n.kids.back();
    h.keyword = n.kind == K::While ? "while" : "for";
  } else if (n.kind == K::If) {
    size_t skip = n.stringValue == "i" ? 1 : 0;
    while (skip < n.kids.size() && n.kids[skip] &&
           (n.kids[skip]->kind == K::DeclStmt || n.kids[skip]->kind == K::Var))
      ++skip;
    h.keyword = "if";
    h.hasElse = skip + 2 < n.kids.size();
    if (skip + 1 < n.kids.size())
      h.body = n.kids[h.hasElse ? skip + 2 : skip + 1];
  }
  return h;
}

/// The conditions of the function and, inside them, the operands of && || !.
/// A parenthesised operand is not opened: `((x = y))` is meant.
void conditions(const ir::Node& fn, const std::function<void(const ir::Node&)>& visit) {
  std::function<void(const ir::Node*)> operand = [&](const ir::Node* n) {
    while (n && n->kind == K::Unexposed && n->kids.size() == 1)
      n = n->kids.front();
    if (!n)
      return;
    visit(*n);
    if ((n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||")) ||
        (n->kind == K::Unary && n->opSpelling == "!")) {
      for (const ir::Node* k : n->kids)
        operand(k);
    }
  };
  flow::walk(fn, [&](const ir::Node& n) {
    const size_t size = n.kids.size();
    if (n.kind == K::While && size >= 2) {
      operand(n.kids[size - 2]);
    } else if (n.kind == K::DoWhile && size == 2) {
      operand(n.kids[1]);
    } else if (n.kind == K::If) {
      size_t skip = n.stringValue == "i" ? 1 : 0;
      while (skip < size && n.kids[skip] &&
             (n.kids[skip]->kind == K::DeclStmt || n.kids[skip]->kind == K::Var))
        ++skip;
      if (skip < size)
        operand(n.kids[skip]);
    } else if (n.kind == K::For && size >= 2) {
      // A condition is the part that is not the initialisation or increment.
      for (size_t i = 0; i + 1 < size; ++i) {
        const ir::Node* k = flow::strip(n.kids[i]);
        if (k && ((k->kind == K::Binary && flow::isComparison(k->opSpelling)) ||
                  (k->kind == K::Binary && (k->opSpelling == "&&" || k->opSpelling == "||"))))
          operand(n.kids[i]);
      }
    } else if (n.kind == K::Conditional && size == 3) {
      operand(n.kids[0]);
    }
  });
}

bool isFunctionType(const ir::Type* t) { return t && t->canonicalKind == ir::Type::Kind::Function; }

bool integral(const ir::Node* n) { return n && n->type && midend::intTypeOf(n->type).has_value(); }

bool integralOrPointer(const ir::Node* n) {
  return n && n->type && (n->type->isPointer || integral(n));
}

/// `x op c` with a constant on one side; op is mirrored when it was on the left.
struct Bound {
  const ir::Node* x = nullptr;
  std::string op;
  long long c = 0;
};

std::optional<Bound> boundOf(const flow::Function& fn, const ir::Node* n) {
  n = flow::strip(n);
  if (!n || n->kind != K::Binary || !flow::isComparison(n->opSpelling) || n->kids.size() != 2)
    return std::nullopt;
  const auto left = fn.constant(n->kids[0]), right = fn.constant(n->kids[1]);
  if (left.has_value() == right.has_value())
    return std::nullopt;
  Bound b;
  b.x = flow::strip(n->kids[left ? 1 : 0]);
  b.c = left ? *left : *right;
  b.op = n->opSpelling;
  if (left && (b.op[0] == '<' || b.op[0] == '>'))
    b.op[0] = b.op[0] == '<' ? '>' : '<';
  if (!b.x || !integral(b.x) || flow::hasSideEffects(*b.x))
    return std::nullopt;
  return b;
}

struct TypeLimit {
  bool value = false; ///< what the comparison always gives
  const char* why = "";
};

/// A comparison with a limit of the type of the other side.
std::optional<TypeLimit> typeLimit(const flow::Function& fn, const ir::Node& n) {
  if (n.kind != K::Binary || !flow::isComparison(n.opSpelling) || n.kids.size() != 2)
    return std::nullopt;
  const auto bound = boundOf(fn, &n);
  if (!bound || !bound->x->type || !fn.isWritten(*bound->x) || fromMacro(fn, n))
    return std::nullopt;
  const ir::Type& t = *bound->x->type;
  const std::string& spelled = t.spelling;
  const ir::Node* constant = flow::strip(n.kids[fn.constant(n.kids[0]) ? 0 : 1]);
  const bool zero =
      bound->c == 0 && constant && constant->kind == K::IntegerLiteral && fn.isWritten(*constant);
  const bool unsignedType = spelled.rfind("unsigned", 0) == 0 || spelled == "size_t" ||
                            (spelled.rfind("uint", 0) == 0 && spelled.ends_with("_t"));
  if (zero && unsignedType && (bound->op == "<" || bound->op == ">="))
    return TypeLimit{bound->op == ">=", "an unsigned value is never below 0"};
  if (spelled == "int" && t.bitWidth == 32) {
    // Not a configuration macro that happens to hold the same number.
    const std::string name = constant ? fn.textAt(*constant, 7) : "";
    if (bound->c == INT_MIN && name == "INT_MIN" && (bound->op == "<" || bound->op == ">="))
      return TypeLimit{bound->op == ">=", "no int is below INT_MIN"};
    if (bound->c == INT_MAX && name == "INT_MAX" && (bound->op == ">" || bound->op == "<="))
      return TypeLimit{bound->op == "<=", "no int is above INT_MAX"};
  }
  return std::nullopt;
}

bool startsLine(const std::string& source, const ir::Node& n) {
  size_t at = std::min<size_t>(n.loc.offset, source.size());
  while (at > 0 && (source[at - 1] == ' ' || source[at - 1] == '\t'))
    --at;
  return at == 0 || source[at - 1] == '\n';
}

/// `x` is used after `check` as an index or as the size of a copy (T-102): a
/// range check of it that cannot reject anything leaves that access unguarded.
bool usedAsIndexAfter(const flow::Function& fn, const ir::Node& x, const ir::Node& check) {
  const std::string key = flow::exprKey(x);
  const auto mentions = [&](const ir::Node* n) {
    return n && flow::any(*n, [&](const ir::Node& k) {
             return (k.kind == K::DeclRef || k.kind == K::MemberRef) && flow::exprKey(k) == key;
           });
  };
  return flow::any(fn.node, [&](const ir::Node& n) {
    if (n.loc.file != check.loc.file || n.loc.offset <= check.loc.offset)
      return false;
    if (n.kind == K::ArraySubscript && n.kids.size() == 2)
      return mentions(n.kids[1]);
    if (n.kind != K::Call || n.kids.size() < 4)
      return false;
    const ir::Node* callee = flow::stripCasts(n.kids[0]);
    static const std::set<std::string> copies{"memcpy",  "memmove", "memset", "strncpy",
                                              "strncat", "read",    "recv",   "fread"};
    if (!callee || !copies.count(callee->name))
      return false;
    return mentions(n.kids[callee->name == "fread" ? 2 : 3]);
  });
}

/// The comparisons that decide an `if`. DEAD_ERROR_CHECK follows the paths to
/// them and reports those that never go one way.
std::set<const ir::Node*> ifConditions(const flow::Function& fn) {
  std::set<const ir::Node*> out;
  const std::function<void(const ir::Node*)> add = [&](const ir::Node* n) {
    n = flow::strip(n);
    if (!n)
      return;
    if (n->kind == K::Binary && (n->opSpelling == "&&" || n->opSpelling == "||")) {
      for (const ir::Node* k : n->kids)
        add(k);
    } else if (n->kind == K::Unary && n->opSpelling == "!" && !n->kids.empty()) {
      add(n->kids[0]);
    } else {
      out.insert(n);
    }
  };
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind == K::If && !n.kids.empty())
      add(n.kids[0]);
  });
  return out;
}

} // namespace

namespace {

bool jumps(const ir::Node& n) {
  const ir::Node* s = flow::strip(&n);
  return s && (s->kind == K::Return || s->kind == K::Break || s->kind == K::Continue ||
               s->kind == K::Goto);
}

} // namespace

MisleadingBlockChecker::MisleadingBlockChecker()
    : FlowChecker("KGM-LOG-012", "MISLEADING_BLOCK", "log", analysis::EngineKind::Lint, 3,
                  analysis::Impact::Medium) {}

void MisleadingBlockChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  if (!fn.source())
    return;
  flow::walk(fn.node, [&](const ir::Node& n) {
    // `if (x);` has no effect wherever it stands.
    if (n.kind == K::If) {
      const Header h = headerOf(n);
      if (h.body && !h.hasElse && h.body->kind == K::NullStmt && startsWith(fn, n, "if") &&
          strayedSemicolon(fn, *h.body))
        out.push_back(defect(fn, n, 483, "the ';' ends the if: what follows always runs"));
    }
    if (n.kind != K::Compound)
      return;
    for (size_t i = 0; i + 1 < n.kids.size(); ++i) {
      const ir::Node* s = n.kids[i];
      const ir::Node* next = n.kids[i + 1];
      if (!s || !next)
        continue;
      const Header h = headerOf(*s);
      if (!h.body || !h.keyword || !startsWith(fn, *s, h.keyword))
        continue;
      if (h.body->kind == K::NullStmt) {
        // `while (next());` is a loop on its own; with a block behind it is not.
        if (s->kind != K::If && next->kind == K::Compound && strayedSemicolon(fn, *h.body))
          out.push_back(defect(fn, *s, 483, "the ';' ends the loop: the block behind runs once"));
        continue;
      }
      if (h.body->kind == K::Compound || h.body->kind == K::If || next->kind == K::NullStmt ||
          next->kind == K::DeclStmt || next->kind == K::Label || next->kind == K::Case ||
          next->kind == K::Default || !fn.isWritten(*h.body) || !fn.isWritten(*next) ||
          fromMacro(fn, *next))
        continue;
      bool misleading = false;
      if (next->loc.line == h.body->loc.line) {
        // `if (x) a(); b();` — the compact `...; break;` is not taken for this.
        // Behind `return;` and its like, nobody takes the rest for guarded.
        const bool more =
            i + 2 < n.kids.size() && n.kids[i + 2] && n.kids[i + 2]->loc.line == next->loc.line;
        // Only when the line is the header, its body and one more: in densely written code
        // several statements on a line are the style, not a mistake.
        misleading = next->kind != K::Break && next->kind != K::Continue && !jumps(*h.body) &&
                     startsLine(*fn.source(), *s) && !more;
      } else if (h.body->loc.line > s->loc.line) {
        bool begins = false;
        const std::string body = indentOf(fn, *h.body);
        const std::string after = indentOf(fn, *next, &begins);
        const std::string head = indentOf(fn, *s);
        misleading =
            begins && after == body && body.size() > head.size() &&
            fn.between(h.body->loc.offset, next->loc.offset).find('#') == std::string::npos;
      }
      if (misleading)
        out.push_back(defect(fn, *next, 483,
                             std::string("looks guarded by the '") + h.keyword +
                                 "' but always runs: the braces are missing"));
    }
  });
}

OperatorMisuseChecker::OperatorMisuseChecker()
    : FlowChecker("KGM-LOG-013", "OPERATOR_MISUSE", "log", analysis::EngineKind::Lint, 3,
                  analysis::Impact::Medium) {}

void OperatorMisuseChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  const auto definedFunction = [&](const ir::Node* n) -> const ir::Node* {
    n = flow::strip(n);
    return n && n->kind == K::DeclRef && isFunctionType(n->type) &&
                   fn.isDefinedFunction(n->declId) && !fromMacro(fn, *n)
               ? n
               : nullptr;
  };
  const auto address = [&](const ir::Node& at, const ir::Node& f) {
    out.push_back(defect(fn, at, 480,
                         "the address of '" + f.name + "' is never null: was a call intended?",
                         f.name));
  };
  conditions(fn.node, [&](const ir::Node& n) {
    if (const ir::Node* f = definedFunction(&n))
      address(n, *f);
    if (n.kind == K::Binary && n.opSpelling == "=" && n.kids.size() == 2 && fn.isWritten(n) &&
        fn.constant(n.kids[1])) {
      const ir::Node* target = flow::strip(n.kids[0]);
      const std::string name = target && target->kind == K::DeclRef ? target->name : "";
      out.push_back(
          defect(fn, n, 481, "a constant is assigned in a condition: was '==' intended?", name));
    }
  });
  // Statements that are only a comparison. The value of the last statement of
  // a `({ ... })` is used.
  std::set<const ir::Node*> values;
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind == K::Unexposed) {
      for (const ir::Node* k : n.kids) {
        if (k && k->kind == K::Compound && !k->kids.empty())
          values.insert(k->kids.back());
      }
    }
  });
  const auto statement = [&](const ir::Node* s) {
    if (!s || values.count(s))
      return;
    const ir::Node* n = flow::strip(s);
    if (n && n->kind == K::Binary && flow::isComparison(n->opSpelling) && fn.isWritten(*n) &&
        !fromMacro(fn, *s))
      out.push_back(
          defect(fn, *n, 482, "the result of this comparison is not used: was '=' intended?"));
  };
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind == K::Compound) {
      for (const ir::Node* k : n.kids)
        statement(k);
    } else if (n.kind == K::If || n.kind == K::While || n.kind == K::For) {
      const Header h = headerOf(n);
      statement(h.body);
    }
    if (n.kind == K::Binary && (n.opSpelling == "==" || n.opSpelling == "!=") &&
        n.kids.size() == 2) {
      for (int i = 0; i < 2; ++i) {
        const ir::Node* f = definedFunction(n.kids[i]);
        const auto other = fn.constant(flow::stripCasts(n.kids[1 - i]));
        if (f && other && *other == 0)
          address(n, *f);
      }
    }
  });
}

TautologicalExprChecker::TautologicalExprChecker()
    : FlowChecker("KGM-LOG-004", "TAUTOLOGICAL_EXPR", "log", analysis::EngineKind::Lint, 3,
                  analysis::Impact::Low) {}

void TautologicalExprChecker::check(const flow::Function& fn, std::vector<analysis::Defect>& out) {
  const std::set<const ir::Node*> conditions = ifConditions(fn);
  const auto report = [&](const ir::Node& n, bool value, const std::string& why) {
    out.push_back(defect(fn, n, value ? 571 : 570,
                         std::string("always ") + (value ? "true: " : "false: ") + why));
  };
  /// A vacuous range check of a value that then indexes is a matter of bounds too.
  const auto ranged = [&](const ir::Node& n, bool value, const std::string& why,
                          const ir::Node& x) {
    report(n, value, why);
    if (usedAsIndexAfter(fn, x, n))
      out.back().taxonomy.cwe.push_back(129);
  };
  const auto literal = [&](const ir::Node* n) {
    n = flow::stripCasts(n);
    return n && (n->kind == K::IntegerLiteral || n->kind == K::CharacterLiteral);
  };
  const auto same = [&](const ir::Node& a, const ir::Node& b) {
    return flow::exprKey(a) == flow::exprKey(b) && !flow::hasSideEffects(a);
  };
  flow::walk(fn.node, [&](const ir::Node& n) {
    if (n.kind != K::Binary || n.kids.size() != 2 || !n.kids[0] || !n.kids[1])
      return;
    const std::string& op = n.opSpelling;
    const ir::Node* a = flow::strip(n.kids[0]);
    const ir::Node* b = flow::strip(n.kids[1]);
    if (!a || !b)
      return;
    if (op == "&&" || op == "||") {
      const bool both = op == "&&";
      if (!fn.isWritten(n))
        return;
      for (const auto& [x, y] : {std::pair{a, b}, std::pair{b, a}}) {
        if (y->kind == K::Unary && y->opSpelling == "!" && !y->kids.empty() &&
            same(*x, *y->kids.front())) {
          report(n, !both, "a value and its negation");
          return;
        }
      }
      const auto x = boundOf(fn, a), y = boundOf(fn, b);
      if (!x || !y || flow::exprKey(*x->x) != flow::exprKey(*y->x))
        return;
      if (both && x->op == "==" && y->op == "==" && x->c != y->c) {
        report(n, false, "one value cannot equal two constants");
      } else if (!both && x->op == "!=" && y->op == "!=" && x->c != y->c) {
        report(n, true, "one value differs from one of two constants: was '&&' intended?");
      } else {
        for (const auto& [low, high] : {std::pair{&*x, &*y}, std::pair{&*y, &*x}}) {
          if (low->op[0] != '>' || high->op[0] != '<')
            continue;
          // Smallest and largest value the two bounds admit.
          const long long from = low->c + (low->op == ">" ? 1 : 0);
          const long long to = high->c - (high->op == "<" ? 1 : 0);
          if (both && from > to)
            ranged(n, false, "no value is inside both bounds", *low->x);
          else if (!both && from <= to + 1)
            ranged(n, true, "every value is inside one of the bounds: was '&&' intended?", *low->x);
        }
      }
      return;
    }
    if (!flow::isComparison(op))
      return;
    const auto ca = fn.constant(a), cb = fn.constant(b);
    // `40 > 2` is a constant put there on purpose, like `if (1)`.
    if ((op == "==" || op == "!=") && literal(a) && literal(b) && ca && cb && fn.isWritten(n)) {
      if (const auto v = fn.constant(&n))
        report(n, *v != 0, "two literals are compared");
      return;
    }
    // x == x, x < x. A float may be NaN.
    if (!ca && !cb && integralOrPointer(a) && integralOrPointer(b) && same(*a, *b)) {
      if (fn.isWritten(n))
        report(n, op == "==" || op == "<=" || op == ">=", "both sides are the same");
      return;
    }
    // x == x - 1
    if ((op == "==" || op == "!=") && integral(a) && integral(b)) {
      for (const auto& [x, y] : {std::pair{a, b}, std::pair{b, a}}) {
        if (y->kind != K::Binary || (y->opSpelling != "+" && y->opSpelling != "-") ||
            y->kids.size() != 2)
          continue;
        const auto c = fn.constant(y->kids[1]);
        if (c && *c != 0 && *c > -128 && *c < 128 && !fn.constant(x) && same(*x, *y->kids[0]) &&
            fn.isWritten(n)) {
          report(n, op == "!=", "a value never equals itself plus a constant");
          return;
        }
      }
    }
    // (x & mask) == value with bits outside the mask.
    if ((op == "==" || op == "!=") && (ca.has_value() != cb.has_value())) {
      const ir::Node* masked = ca ? b : a;
      const long long value = ca ? *ca : *cb;
      if (masked->kind == K::Binary && (masked->opSpelling == "&" || masked->opSpelling == "|") &&
          masked->kids.size() == 2) {
        const auto left = fn.constant(masked->kids[0]), right = fn.constant(masked->kids[1]);
        if (left.has_value() != right.has_value() && value >= 0) {
          const long long mask = left ? *left : *right;
          const bool never = mask >= 0 && (masked->opSpelling == "&" ? (value & ~mask) != 0
                                                                     : (mask & ~value) != 0);
          if (never && fn.isWritten(n))
            report(n, op == "!=", "the constant has bits the mask never gives");
        }
        return;
      }
    }
    // Limits of the type. A dead error check is DEAD_ERROR_CHECK's.
    if (const auto limit = typeLimit(fn, n); limit && !conditions.count(&n))
      report(n, limit->value, limit->why);
  });
}

} // namespace kagami::checkers
