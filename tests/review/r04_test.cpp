// docs/review/0001 R04 — frontend drops child expressions/statements.
#include "review/support.h"

#include "midend/int_type.h"

KAGAMI_REVIEW_CASES(
    R04,
    Case{"nullptr_method", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "struct A{ int m(){ int* p=nullptr; return *p; } };"},
    Case{"nullptr_try", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ int* p=0; try { return *p; } catch(...) { return 1; } }"},
    Case{"nullptr_lambda", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ auto g=[]{ int* p=0; return *p; }; return g(); }"},
    Case{"nullptr_range_for", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ int a[2]={1,2}; int* p=0; int s=0; for(int v:a) s+=v+*p; return s; }"},
    Case{"ternary_deref", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(int c){ int *p=0; return c ? *p : 0; }"},
    Case{"null_macro", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "#define NULL ((void*)0)\nint f(void){ int *p=NULL; return *p; }"},
    Case{"new_leak", "cpp", "LEAK", true, "void f(){ int* p=new int(1); *p=2; }"},
    Case{"use_after_delete", "cpp", "USE_AFTER_FREE", true,
         "int f(){ int* p=new int(1); delete p; return *p; }"},
    Case{"double_delete", "cpp", "DOUBLE_FREE", true,
         "void f(){ int* p=new int(1); delete p; delete p; }"},
    Case{"delete_is_a_use", "cpp", "UNUSED_VARIABLE", false,
         "void f(int* q){ int* p=q; delete p; }"},
    Case{"range_for_is_a_use", "cpp", "UNUSED_VARIABLE", false,
         "int f(){ int a[2]={1,2}; int s=0; for(int v:a) s+=v; return s; }"},
    Case{"commented_operator", "c", "DIV_BY_ZERO", true,
         "int f(void){ int d=0; int x=1 /*ok*/ / d; return x; }"},
    Case{"unevaluated_sizeof", "c", "DIV_BY_ZERO", false,
         "int f(void){ int d=0; int x=(int)sizeof(1/d); return x; }"});

// Done criterion: every targeted C++ construct has a defect / no-defect pair.
KAGAMI_REVIEW_CASES(
    R04Pairs,
    Case{"nullptr_method_ok", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "struct A{ int m(){ int v=1; int* p=nullptr; p=&v; return *p; } };"},
    Case{"ternary_guarded", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(int c){ int *p=0; int x = p ? *p : c; return x; }"},
    Case{"ternary_return_guarded", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(void){ int *p=0; return p != 0 ? *p : 0; }"},
    Case{"ternary_div_guarded", "c", "DIV_BY_ZERO", false,
         "int f(void){ int d=0; int x = d ? 1/d : 0; return x; }"},
    Case{"try_ok", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(){ int v=1; int* p=&v; try { return *p; } catch(...) { return 1; } }"},
    Case{"catch_handler", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "void g(); int f(){ int* p=0; try { g(); } catch(...) { return *p; } return 0; }"},
    Case{"throw_operand", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "void f(){ int* p=0; throw *p; }"},
    Case{
        "delete_in_try_and_catch", "cpp", "DOUBLE_FREE", false,
        "void g(); void f(){ int* p=new int(1); try { g(); delete p; } catch(...) { delete p; } }"},
    Case{"array_delete_ok", "cpp", "LEAK", false,
         "void f(){ int* p=new int[4]; p[0]=1; delete[] p; }"},
    Case{"array_new_leak", "cpp", "LEAK", true, "void f(){ int* p=new int[4]; p[0]=1; }"},
    Case{"placement_new_is_not_heap", "cpp", "LEAK", false,
         "#include <new>\nvoid f(){ char b[sizeof(int)]; int* p=new (b) int(1); *p=2; }"},
    Case{"nothrow_new_leak", "cpp", "LEAK", true,
         "#include <new>\nvoid f(){ int* p=new (std::nothrow) int(1); if(p) *p=2; }"},
    Case{"lambda_ok", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(){ auto g=[]{ int v=1; int* p=&v; return *p; }; return g(); }"},
    Case{"lambda_ref_init", "cpp", "UNINIT_SCALAR", false,
         "int f(){ int x; auto g=[&]{ x=1; }; g(); return x; }"},
    Case{"lambda_ref_assign", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(){ int v=1; int* p=0; auto g=[&p,&v]{ p=&v; }; g(); return *p; }"},
    Case{"lambda_delete_is_no_leak", "cpp", "LEAK", false,
         "void f(){ int* p=new int(1); auto g=[p]{ delete p; }; g(); }"},
    Case{"lambda_capture_is_a_use", "cpp", "UNUSED_VARIABLE", false,
         "int f(){ int k=1; auto g=[k]{ return k; }; return g(); }"},
    Case{"range_for_ok", "cpp", "UNINIT_SCALAR|UNINIT_MEMBER|UNINIT_PTR", false,
         "struct P{int x;}; int f(){ P a[2]={{1},{2}}; int s=0; for(P v:a) s+=v.x; return s; }"},
    Case{"ctor_init_list_deref", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "struct A{ int v; int w; A(int a):v(a),w(v){} }; int f(){ A a(1); return 0; }"},
    Case{"unevaluated_alignof_noexcept", "cpp", "DIV_BY_ZERO", false,
         "int f(){ int d=0; bool n=noexcept(1/d); decltype(1/d) z=1; return n ? z : 0; }"},
    Case{"gnu_null", "cpp", "FORWARD_NULL|DEREF_AFTER_NULL", true,
         "int f(){ int* p=__null; return *p; }"});

// ---- T-74a: literals that come from macros ---------------------------------

namespace {

const char* const kMacroHeader = "#define TEN 10\n"
                                 "#define NEST TEN\n"
                                 "#define PASTE(a, b) a##b\n"
                                 "#define ID(x) (x)\n"
                                 "#define BIG 0xFFFFFFFFFFFFFFFFULL\n"
                                 "#define WIDE 5000000000LL\n"
                                 "#define UMAX 4294967295u\n"
                                 "#define BIN 0b101\n"
                                 "#define OCT 017\n"
                                 "#define HALF 0.5\n"
                                 "#define LETTER 'A'\n"
                                 "#define WORD \"ab\" \"c\"\n";

struct Parsed {
  TempDir tmp;
  frontend::ParseResult res;
  explicit Parsed(const std::string& src, const std::string& ext = "c") {
    tmp.write("m.h", kMacroHeader);
    const std::string file = tmp.write("t." + ext, src);
    frontend::ClangFrontend fe;
    frontend::ParseOptions po;
    if (ext != "c")
      po.clangArgs = {"-std=c++20"};
    res = fe.parse(file, po);
    EXPECT_TRUE(res.ok) << res.error;
  }
  /// The initializer of variable `name`, without wrappers.
  const ir::Node* init(const std::string& name) {
    const ir::Node* v = ir::findDecl(res.tu, name);
    EXPECT_TRUE(v && !v->kids.empty()) << name;
    return v && !v->kids.empty() ? ir::stripWrappers(v->kids.back()) : nullptr;
  }
  long long value(const std::string& name) {
    const ir::Node* n = init(name);
    EXPECT_TRUE(n && n->intValue) << name;
    return n && n->intValue ? *n->intValue : -12345;
  }
  std::string text(const std::string& name) {
    const ir::Node* n = init(name);
    return n ? n->stringValue : "?";
  }
};

} // namespace

TEST(R04Macro, IntegerValuesComeFromClang) {
  Parsed p("#include <limits.h>\n#include <stdbool.h>\n#include \"m.h\"\n"
           "void f(void){\n"
           " int t = true; int z = false; int m = INT_MAX; int n = TEN; int nest = NEST;\n"
           " int paste = PASTE(1, 2); int arg = ID(7); unsigned long long big = BIG;\n"
           " long long wide = WIDE; unsigned um = UMAX; int bin = BIN; int oct = OCT;\n"
           " int plain = 0x10; int line = __LINE__;\n"
           "}\n");
  EXPECT_EQ(p.value("t"), 1);
  EXPECT_EQ(p.value("z"), 0);
  EXPECT_EQ(p.value("m"), 2147483647);
  EXPECT_EQ(p.value("n"), 10);
  EXPECT_EQ(p.value("nest"), 10);
  EXPECT_EQ(p.value("paste"), 12);
  EXPECT_EQ(p.value("arg"), 7);
  EXPECT_EQ(p.value("big"), -1); // the 64-bit pattern
  EXPECT_EQ(p.value("wide"), 5000000000LL);
  EXPECT_EQ(p.value("um"), 4294967295LL);
  EXPECT_EQ(p.value("bin"), 5);
  EXPECT_EQ(p.value("oct"), 15);
  EXPECT_EQ(p.value("plain"), 16);
  EXPECT_EQ(p.value("line"), 8);
#ifdef _WIN32
  EXPECT_EQ(p.text("m"), "2147483647");
#else
  EXPECT_EQ(p.text("m"), ""); // INT_MAX is __INT_MAX__, spelled in no file
#endif
  EXPECT_EQ(p.text("n"), "10");
  EXPECT_EQ(p.text("nest"), "10");
  EXPECT_EQ(p.text("arg"), "7");
  EXPECT_EQ(p.text("plain"), "0x10");
  EXPECT_EQ(p.text("paste"), ""); // only exists in clang's scratch buffer
}

TEST(R04Macro, OtherLiteralKinds) {
  Parsed p("#include \"m.h\"\n"
           "void f(){\n"
           " double h = HALF; double e = 1'000.5; int sep = 1'000; char c = LETTER;\n"
           " char d = '\\n'; const char* w = WORD; bool b = true; int n = TEN;\n"
           "}\n",
           "cpp");
  ASSERT_TRUE(p.init("h") && p.init("h")->floatValue);
  EXPECT_DOUBLE_EQ(*p.init("h")->floatValue, 0.5);
  ASSERT_TRUE(p.init("e") && p.init("e")->floatValue);
  EXPECT_DOUBLE_EQ(*p.init("e")->floatValue, 1000.5);
  EXPECT_EQ(p.value("sep"), 1000);
  EXPECT_EQ(p.value("c"), 'A');
  EXPECT_EQ(p.value("d"), '\n');
  EXPECT_EQ(p.value("b"), 1);
  EXPECT_EQ(p.text("c"), "'A'");
  EXPECT_EQ(p.text("h"), "0.5");
  EXPECT_EQ(p.text("w"), "\"abc\"");
  EXPECT_EQ(p.value("n"), 10);
}

TEST(R04Macro, MacroConstantsFoldInRanges) {
  Parsed p("#include <limits.h>\nvoid f(void){ int a = INT_MAX - 1; }\n");
  const ir::Node* n = p.init("a");
  ASSERT_TRUE(n);
  ASSERT_EQ(n->kids.size(), 2u);
  const ir::Node* lhs = ir::stripWrappers(n->kids[0]);
  const ir::Node* rhs = ir::stripWrappers(n->kids[1]);
  ASSERT_TRUE(lhs->intValue && rhs->intValue);
  const midend::IntType type{32, true, false};
  const auto r = midend::foldBinary(n->opSpelling, *lhs->intValue, type, *rhs->intValue, type);
  ASSERT_TRUE(r.value);
  EXPECT_EQ(*r.value, 2147483646);
}

TEST(R04Macro, TrueLoopHasNoExitEdge) {
  Parsed p("#include <stdbool.h>\n#define FOREVER 1\n"
           "void f(void){ while (true) {} }\nvoid g(void){ while (FOREVER) {} }\n");
  for (const char* name : {"f", "g"}) {
    ir::Node* fn = ir::findDecl(p.res.tu, name);
    ASSERT_TRUE(fn);
    const auto cfg = midend::buildCfg(fn);
    for (const auto& blk : cfg->blocks)
      for (const auto& e : blk.succs)
        EXPECT_NE(e.cond, "exit") << name << ": " << midend::dumpCfgText(*cfg);
  }
}

KAGAMI_REVIEW_CASES(
    R04Literals,
    Case{"macro_nonzero_divisor", "c", "DIV_BY_ZERO", false,
         "#define TWO 2\nint f(void){ int d=TWO; int x=1/d; return x; }"},
    Case{"macro_zero_divisor", "c", "DIV_BY_ZERO", true,
         "#define NONE 0\nint f(void){ int d=NONE; int x=1/d; return x; }"},
    Case{"int_max_overflow", "c", "INTEGER_OVERFLOW", true,
         "#include <limits.h>\nint f(void){ int x=INT_MAX; return x+1; }"},
    Case{"after_endless_true_loop", "c", "DEAD_CODE", true,
         "#include <stdbool.h>\nvoid g(void); int f(void){ while(true){ g(); } return 1; }"});

// Every member of a class template is analyzed, in every language standard,
// and a method of a local class belongs to that method only.
TEST(R04, TemplateBodiesAndMembersNextToANestedClass) {
  for (const std::string std : {"-std=c++14", "-std=c++17", "-std=c++20"}) {
    TempDir t;
    t.write("a.cpp", "template <class T> int ft(T) {\n"
                     "  int* p = 0; return *p; }\n"
                     "template <class T> class C {\n public:\n"
                     "  int before() { int* p = 0; return *p; }\n"
                     "  class N { int inner() { int* p = 0; return *p; } };\n"
                     "  int after() { int* p = 0; return *p; }\n"
                     "};\n");
    const auto r = runCli("analyze \"" + t.root.generic_string() + "\" --no-store --out \"" +
                          t.path("o/r.json") + "\" --clang-arg " + std);
    EXPECT_NE(r.out.find("analyze: 4 functions,"), std::string::npos) << std << "\n" << r.out;
    const std::string json = slurp(t.path("o/r.json"));
    for (const std::string line : {"2", "5", "6", "7"})
      EXPECT_TRUE(std::regex_search(json, std::regex("\"line\":\\s*" + line + ",")))
          << std << " line " << line;
  }
}

KAGAMI_REVIEW_CASES(
    R04LocalClass,
    Case{"called_from_a_local_class_method", "cpp", "UNUSED_FUNCTION", false,
         "static int helper(int a){ return a+1; }\n"
         "int main(){ struct L { int run(int a){ return helper(a); } }; L l; return l.run(1); }"},
    Case{"called_from_nowhere", "cpp", "UNUSED_FUNCTION", true,
         "static int helper(int a){ return a+1; }\n"
         "int main(){ struct L { int run(int a){ return a; } }; L l; return l.run(1); }"});

TEST(R04, LocalClassMethodIsReportedOnce) {
  TempDir t;
  t.write("a.cpp", "int outer() {\n"
                   "  struct L { int m() { int* p = 0; return *p; } };\n"
                   "  L l;\n  return l.m();\n}\n");
  runCli("analyze \"" + t.root.generic_string() + "\" --no-store --out \"" + t.path("o/r.json") +
         "\"");
  const std::string json = slurp(t.path("o/r.json"));
  EXPECT_NE(json.find("\"function\": \"m\""), std::string::npos) << json;
  EXPECT_EQ(json.find("\"function\": \"outer\""), std::string::npos) << json;
}
