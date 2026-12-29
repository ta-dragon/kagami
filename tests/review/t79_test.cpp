// T-79: the shared path-sensitive engine (R02, R10): unknown effects, scopes,
// aliases, ownership, exceptions, loops, budgets and traces.
#include "review/support.h"

#include "backend/parallel.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long long); extern void free(void*); "                             \
  "extern void* realloc(void*, unsigned long long); extern int cond(void); "                       \
  "extern void use(int*);\n"
#define NUL "FORWARD_NULL|DEREF_AFTER_NULL"
#define DEAD "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK"
#define HEAP "USE_AFTER_FREE|DOUBLE_FREE"

KAGAMI_REVIEW_CASES(
    T79,
    // --- no stale values after a write whose value is unknown ---
    Case{"assigned_from_call", "c", DEAD, false,
         DECLS "int f(void){ int r=0; r=cond(); if(r) return 1; return 0; }"},
    Case{"compound_assignment", "c", DEAD, false,
         DECLS "int f(void){ int r=0; r+=cond(); if(r) return 1; return 0; }"},
    Case{"increment", "c", DEAD, false,
         DECLS "int f(int n){ int r=0; while(n--) r++; if(r) return 1; return 0; }"},
    Case{"increment_value", "c", "DEAD_ERROR_CHECK", true,
         DECLS "int f(void){ int r=0; ++r; if(r==1) return 1; return 0; }"},
    Case{"out_parameter", "c", NUL, false,
         "extern void get(int**);\nint f(void){ int *p=0; get(&p); return *p; }"},
    Case{"reference_parameter", "cpp", NUL, false,
         "void get(int*&);\nint f(){ int *p=nullptr; get(p); return *p; }"},
    Case{"lambda_reference_capture", "cpp", NUL, false,
         "extern int v;\nint f(){ int *p=nullptr; auto set=[&]{ p=&v; }; set(); return *p; }"},
    Case{"loop_assignment", "c", NUL, false,
         DECLS "int f(int n,int *q){ int *p=0; int i; for(i=0;i<n;i++) p=q; if(n>0) return 0; "
               "while(!p) p=q; return *p; }"},
    Case{"goto_back_edge", "c", DEAD, false,
         DECLS "int f(void){ int i=0; loop: i++; if(i<3) goto loop; return i; }"},
    Case{"store_through_unknown_pointer", "c", DEAD, false,
         "int f(int **pp){ int x=0; int *p=&x; *pp=p; if(*p) return 1; return 0; }"},
    Case{"global_after_call", "c", DEAD, false,
         DECLS "int g;\nint f(void){ g=0; use(0); if(g) return 1; return 0; }"},
    Case{"member_after_call", "c", DEAD, false,
         "struct S{int v;}; extern void fill(struct S*);\n"
         "int f(struct S *s){ s->v=0; fill(s); if(s->v) return 1; return 0; }"},
    Case{"member_keeps_value", "c", "DEAD_ERROR_CHECK", true,
         "struct S{int v;};\nint f(struct S *s){ s->v=0; if(s->v) return 1; return 0; }"},
    Case{"same_unknown_twice", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(int flags,int *q){ int *p=0; if(flags&1) p=q; if(flags&1) return *p; return 0; }"},
    // --- scopes and evaluation order ---
    Case{"shadowed_free", "c", HEAP, false,
         DECLS "void f(void){ int *p=malloc(4); { int *p=malloc(4); free(p); } free(p); }"},
    Case{"shadowed_null", "c", NUL, true,
         "int f(int *q){ int *p=0; { int *p=q; (void)p; } return *p; }"},
    Case{"or_guard", "c", NUL, false, "int f(int *p){ if(!p || !*p) return 0; return *p; }"},
    Case{"conditional_guard", "c", NUL, false, "int f(void){ int *p=0; return p ? *p : 0; }"},
    Case{"conditional_null_arm", "c", NUL, true,
         DECLS "int f(int *q){ int *p = cond() ? q : 0; return *p; }"},
    Case{"comma", "c", NUL, true, "int f(void){ int *p; int x=(p=0, *p); return x; }"},
    // --- aliases and release ---
    Case{"alias_use_after_free", "c", "USE_AFTER_FREE", true,
         DECLS "int f(void){ int *p=malloc(4); int *q=p; if(!p) return 0; free(p); return *q; }"},
    Case{"alias_double_free", "c", "DOUBLE_FREE", true,
         DECLS "void f(void){ int *p=malloc(4); int *q=p; free(p); free(q); }"},
    Case{"parameter_double_free", "c", "DOUBLE_FREE", true,
         DECLS "void f(int *p){ free(p); free(p); }"},
    Case{"free_null", "c", "DOUBLE_FREE|LEAK", false,
         DECLS "void f(void){ int *p=0; free(p); free(p); }"},
    Case{"free_then_reassign", "c", HEAP, false,
         DECLS "void f(void){ int *p=malloc(4); free(p); p=malloc(4); free(p); }"},
    Case{"allocate_in_loop", "c", "LEAK|USE_AFTER_FREE|DOUBLE_FREE", false,
         DECLS "void f(int n){ int i; for(i=0;i<n;i++){ int *p=malloc(4); if(!p) break; *p=i; "
               "free(p); } }"},
    Case{"realloc_keeps_old_on_failure", "c", "LEAK|DOUBLE_FREE|USE_AFTER_FREE", false,
         DECLS "void f(void){ char *p=malloc(4); char *q; if(!p) return; q=realloc(p,8); "
               "if(!q){ free(p); return; } free(q); }"},
    Case{"realloc_old_pointer_used", "c", "USE_AFTER_FREE", true,
         DECLS "int f(void){ char *p=malloc(4); char *q; if(!p) return 0; q=realloc(p,8); "
               "if(!q) return 0; free(q); return *p; }"},
    Case{"realloc_overwrites_on_failure", "c", "LEAK", false,
         DECLS "void f(void){ int *p=malloc(4); p=realloc(p,8); free(p); }"},
    // --- ownership leaves the function ---
    Case{"returned", "c", "LEAK", false, DECLS "void* f(void){ void *p=malloc(4); return p; }"},
    Case{"stored_global", "c", "LEAK", false,
         DECLS "int *g;\nvoid f(void){ int *p=malloc(4); g=p; }"},
    Case{"stored_out_parameter", "c", "LEAK", false, DECLS "void f(int **out){ *out=malloc(4); }"},
    Case{"stored_member", "c", "LEAK", false,
         DECLS "struct S{int *d;};\nvoid f(struct S *s){ s->d=malloc(4); }"},
    Case{"passed_to_unknown", "c", "LEAK", false,
         DECLS "void f(void){ int *p=malloc(4); use(p); }"},
    Case{"noreturn_is_not_a_leak", "c", "LEAK", false,
         DECLS
         "extern void exit(int);\nvoid f(void){ int *p=malloc(4); if(!p) exit(1); exit(0); }"},
    Case{"lost_reference", "c", "LEAK", true, DECLS "void f(void){ int *p=malloc(4); p=0; }"},
    // --- exceptions and switch ---
    Case{"throw_leaks", "cpp", "LEAK", true,
         "void f(int n){ int *p=new int(1); if(n) throw n; delete p; }"},
    Case{"catch_releases", "cpp", "LEAK|DOUBLE_FREE|USE_AFTER_FREE", false,
         "void g();\nvoid f(){ int *p=new int(1); try { g(); } catch(...) { delete p; return; } "
         "delete p; }"},
    Case{"double_delete", "cpp", "DOUBLE_FREE", true,
         "void f(){ int *p=new int(1); delete p; delete p; }"},
    Case{"switch_exclusive", "c", "DOUBLE_FREE|LEAK", false,
         DECLS "void f(int n){ int *p=malloc(4); switch(n){ case 1: free(p); break; "
               "case 2: free(p); break; default: free(p); } }"},
    Case{"switch_one_case_leaks", "c", "LEAK", true,
         DECLS "void f(int n){ int *p=malloc(4); switch(n){ case 1: break; default: free(p); } }"},
    Case{"switch_fallthrough", "c", "DOUBLE_FREE", true,
         DECLS
         "void f(int n){ int *p=malloc(4); switch(n){ case 1: free(p); default: free(p); } }"},
    // --- evidence for zero and null ---
    Case{"checked_for_zero_then_divided", "c", "DIV_BY_ZERO", true,
         "int f(int x,int z){ if(z==0){} return x/z; }"},
    Case{"unconstrained_divisor", "c", "DIV_BY_ZERO", false, "int f(int x,int z){ return x/z; }"},
    Case{"unconstrained_pointer", "c", NUL, false, "int f(int *p){ return *p; }"},
    // --- null constants spelled by macros, and arithmetic that fixes a value ---
    Case{
        "macro_null_compare", "c", NUL, false,
        "#define Z_NULL 0\nint f(char *p){ int a = p == Z_NULL ? 0 : 8; if(p != Z_NULL) return *p; "
        "return a; }"},
    Case{"macro_null_assign", "c", "NULL_ASSIGN_THEN_CHECK", true,
         "#define Z_NULL 0\nint f(void){ char *p = Z_NULL; if(p != Z_NULL) return *p; return 0; }"},
    Case{"product_with_zero", "c", "DIV_BY_ZERO", false,
         "int f(unsigned size, unsigned n, int (*rd)(unsigned)){ unsigned len = n * size; "
         "if(size && len / size != n) return 0; return len ? rd(len) / size : 0; }"},
    // --- loops terminate ---
    Case{"nested_loops", "c", "DOUBLE_FREE|LEAK|USE_AFTER_FREE", false,
         DECLS "void f(int n){ int i,j,k; int *p=malloc(4); for(i=0;i<n;i++) for(j=0;j<i;j++) "
               "for(k=0;k<j;k++) { if(cond()) continue; if(p) *p=i+j+k; } free(p); }"});

// A condition that may or may not be met must not be claimed constant, but one
// that only malloc decides must not be claimed either.
TEST(T79, AllocationResultMayBeNull) {
  for (const auto& d : analyzeSource(
           DECLS "int f(void){ int *p=malloc(4); if(!p) return 1; free(p); return 0; }")) {
    EXPECT_NE(d.checker.name, "DEAD_ERROR_CHECK");
    EXPECT_NE(d.checker.name, "NULL_ASSIGN_THEN_CHECK");
  }
}

TEST(T79, TraceIsOneExecutablePathInOrder) {
  const std::string src = DECLS "void f(int a, int b){\n" // line 2
                                "  int *p = malloc(4);\n" // 3
                                "  int other = 7;\n"      // 4
                                "  if (a > 0)\n"          // 5
                                "    other++;\n"          // 6
                                "  if (b)\n"              // 7
                                "    free(p);\n"          // 8
                                "  free(p);\n"            // 9
                                "}\n";
  std::vector<analysis::Defect> found;
  for (auto& d : analyzeSource(src))
    if (d.checker.name == "DOUBLE_FREE")
      found.push_back(d);
  ASSERT_EQ(found.size(), 1u);
  std::vector<std::string> trace;
  for (const auto& e : found[0].events)
    trace.push_back(e.kind + ":" + std::to_string(e.loc.line) +
                    (e.hasTaken ? (e.taken ? ":true" : ":false") : ""));
  EXPECT_EQ(trace,
            (std::vector<std::string>{"alloc:3", "branch:7:true", "free:8", "doublefree:9"}));
  EXPECT_FALSE(found[0].sinkAnchor.empty());
}

namespace {
/// 2^18 paths that all differ, so no two of them can be merged.
std::string explosive() {
  std::string src = "extern int cond(void);\nint big(void){ int x=0;\n";
  for (int i = 0; i < 18; ++i)
    src += "  if(cond()) x += " + std::to_string(1 << i) + ";\n";
  return src + "  return x; }\nint small(int a){ return a; }\n";
}
} // namespace

// The object is lost before the path traps, so the leak is still reported.
TEST(T79, LeakBeforeANullDereference) {
  std::set<std::string> found;
  for (const auto& d : analyzeSource(DECLS "int f(void){ int *p=malloc(4); p=0; return *p; }"))
    found.insert(d.checker.name);
  EXPECT_TRUE(found.count("LEAK"));
  EXPECT_TRUE(found.count("DEREF_AFTER_NULL"));
}

TEST(T79, TruncationNamesTheFunction) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", explosive()));
  ASSERT_TRUE(parsed.ok);
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  const auto result = analysis::runAnalysis(parsed.tu, registry);
  EXPECT_EQ(result.truncatedFunctions, std::vector<std::string>{"big"});
  bool marked = false;
  for (const auto& r : result.results) {
    EXPECT_EQ(r.truncated, r.function == "big");
    marked = marked || analysis::resultToJson(r).find("\"truncated\"") != std::string::npos;
  }
  EXPECT_TRUE(marked);
}

/// Loops must settle: facts about values no longer held are dropped, and a
/// loop is everything on its cycle, not the statement ending the latch.
TEST(T79, LoopsSettleInsteadOfRunningOutOfBudget) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write(
      "a.c", "extern int g(int);\n"
             "int f(unsigned have, unsigned n){ for(;;){ if(n) break; have=g(0); "
             "if(have==0) return 0; } return 1; }\n"
             "int h(int n){ int x=0, y=0; for(;;){ if(n) break; x+=g(1); do { y++; } while(0); } "
             "return x+y; }\n"));
  ASSERT_TRUE(parsed.ok);
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  const auto result = analysis::runAnalysis(parsed.tu, registry);
  EXPECT_EQ(result.truncatedFunctions, std::vector<std::string>{});
}

TEST(T79, SameReportsWithOneAndFourJobs) {
  TempDir t;
  const std::string body =
      DECLS "int f(int n){ int *p=malloc(4); if(n) free(p); if(n>1) free(p); return 0; }\n"
            "int g(int *q){ int *p=q; if(cond()) p=0; return *p; }\n";
  for (int i = 0; i < 6; ++i)
    t.write("f" + std::to_string(i) + ".c", body);
  const auto run = [&](unsigned jobs) {
    analysis::CheckerRegistry registry;
    EXPECT_TRUE(cli::registerDefaultCheckers(registry));
    backend::ParallelOptions options;
    options.dir = t.root.generic_string();
    options.jobs = jobs;
    std::string out;
    for (const auto& r : backend::parallelAnalyzeDir(options, registry, {}).results)
      out += analysis::resultToJson(r);
    return out;
  };
  const std::string one = run(1);
  EXPECT_NE(one.find("DOUBLE_FREE"), std::string::npos);
  EXPECT_EQ(one, run(4));
}

TEST(T79, StyleOnlyDoesNotExplore) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", explosive()));
  ASSERT_TRUE(parsed.ok);
  analysis::CheckerRegistry registry;
  ASSERT_TRUE(cli::registerDefaultCheckers(registry));
  analysis::DriverOptions options;
  options.styleOnly = true;
  EXPECT_TRUE(analysis::runAnalysis(parsed.tu, registry, options).truncatedFunctions.empty());
}

// A method or an overloaded operator may write the object it is called on.
KAGAMI_REVIEW_CASES(
    T79Objects,
    Case{"method_writes_object", "cpp", "DIV_BY_ZERO", false,
         "struct S{ int v; void set(int); };\n"
         "int f(int n){ S s; s.v=0; s.set(3); return n/s.v; }"},
    Case{"method_through_pointer", "cpp", "DIV_BY_ZERO", false,
         "struct S{ int v; void set(int); };\n"
         "int f(int n){ S s; s.v=0; S* p=&s; p->set(3); return n/s.v; }"},
    Case{"method_on_null", "cpp", "FORWARD_NULL", true,
         "struct S{ int v; void set(int); };\nvoid f(){ S* p=0; p->set(3); }"},
    Case{"member_operator_writes_object", "cpp", "DIV_BY_ZERO", false,
         "struct S{ int v; void operator+=(int); };\n"
         "int f(int n){ S s; s.v=0; s+=1; return n/s.v; }"},
    Case{"chained_operator_writes_object", "cpp", "DIV_BY_ZERO", false,
         "struct S{ int v; S& operator<<(int); };\n"
         "int f(int n){ S s; s.v=0; s<<1<<2; return n/s.v; }"},
    Case{"extraction_writes_operand", "cpp", "DIV_BY_ZERO", false,
         "struct I{}; I& operator>>(I&, int&);\n"
         "int f(I& in, int n){ int x=0; in>>x; return n/x; }"},
    Case{"const_operand_is_kept", "cpp", "DIV_BY_ZERO", true,
         "struct I{}; I& operator<<(I&, const int&);\n"
         "int f(I& out, int n){ int x=0; out<<x; return n/x; }"},
    Case{"constructor_writes_reference", "cpp", "DIV_BY_ZERO", false,
         "struct G{ G(int&); };\nint f(int n){ int x=0; G g(x); return n/x; }"},
    Case{"constructor_takes_value", "cpp", "DIV_BY_ZERO", true,
         "struct G{ G(int); };\nint f(int n){ int x=0; G g(x); return n/x; }"},
    Case{"copy_keeps_the_source", "cpp", "DIV_BY_ZERO", true,
         "struct S{ int v; ~S(); };\nint f(int n){ S s; s.v=0; S t=s; return n/s.v; }"},
    Case{"no_call_keeps_zero", "cpp", "DIV_BY_ZERO", true,
         "struct S{ int v; void set(int); };\nint f(int n){ S s; s.v=0; return n/s.v; }"});
