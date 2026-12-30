// T-88: the path engine follows calls inside a translation unit.
#include "review/support.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long long); extern void free(void*); "                             \
  "extern int cond(void); extern void use(int*);\n"
#define NUL "FORWARD_NULL|DEREF_AFTER_NULL|NULL_RETURNS"
#define DEAD "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK|DEAD_CODE"
#define UNINIT "UNINIT_SCALAR|UNINIT_PTR|UNINIT_MEMBER"
#define HEAP "USE_AFTER_FREE|DOUBLE_FREE"

KAGAMI_REVIEW_CASES(
    T88,
    // --- source in one function, sink in another ---
    Case{"null_argument", "c", NUL, true,
         "static int read(int *p){ return *p; }\nint f(void){ return read(0); }"},
    Case{"null_argument_guarded", "c", NUL, false,
         "static int read(int *p){ if(!p) return 0; return *p; }\nint f(void){ return read(0); }"},
    Case{"null_returned", "c", NUL, true,
         "static int *none(void){ return 0; }\nint f(void){ return *none(); }"},
    Case{"address_returned", "c", NUL, false,
         "static int v;\nstatic int *some(void){ return &v; }\nint f(void){ return *some(); }"},
    Case{"zero_divisor_argument", "c", "DIV_BY_ZERO", true,
         "static int ratio(int d){ return 100 / d; }\nint f(void){ return ratio(0); }"},
    Case{"nonzero_divisor_argument", "c", "DIV_BY_ZERO", false,
         "static int ratio(int d){ return 100 / d; }\nint f(void){ return ratio(5); }"},
    Case{"uninit_argument_read", "c", UNINIT, true,
         "static int get(int *p){ return *p; }\nint f(void){ int x; return get(&x); }"},
    Case{"callee_initializes", "c", UNINIT, false,
         "static void set(int *p){ *p=1; }\nint f(void){ int x; set(&x); return x; }"},
    Case{"nested_three_deep", "c", NUL, true,
         "static int a(int *p){ return *p; }\nstatic int b(int *p){ return a(p); }\n"
         "static int c(int *p){ return b(p); }\nint f(void){ return c(0); }"},
    Case{"nested_three_deep_guarded", "c", NUL, false,
         "static int a(int *p){ return p ? *p : 0; }\nstatic int b(int *p){ return a(p); }\n"
         "static int c(int *p){ return b(p); }\nint f(void){ return c(0); }"},
    Case{"recursion_ends", "c", NUL, false,
         "static int walk(int n, int *p){ if(n>0) return walk(n-1,p); return p ? *p : n; }\n"
         "int f(void){ return walk(1000000,0); }"},
    Case{"recursion_with_defect", "c", NUL, true,
         "static int walk(int n, int *p){ if(n>0) return walk(n-1,p); return *p; }\n"
         "int f(void){ return walk(0,0); }"},
    // --- correlated conditions across the call ---
    Case{"flag_guards_callee", "c", NUL, false,
         "static int get(int *p,int on){ if(on) return *p; return 0; }\n"
         "int f(void){ return get(0,0); }"},
    Case{"flag_enables_defect", "c", NUL, true,
         "static int get(int *p,int on){ if(on) return *p; return 0; }\n"
         "int f(void){ return get(0,1); }"},
    Case{"status_guards_output", "c", NUL "|" UNINIT, false,
         "static int find(int k,int *out){ if(k<0) return 0; *out=k; return 1; }\n"
         "int f(int k){ int v; if(!find(k,&v)) return 0; return v; }"},
    Case{"status_ignored", "c", UNINIT, true,
         "static int find(int k,int *out){ if(k<0) return 0; *out=k; return 1; }\n"
         "int f(int k){ int v; find(k,&v); return v; }"},
    Case{"callee_test_is_no_evidence", "c", NUL, false,
         "static int probe(int *p){ if(p) return 1; return 0; }\n"
         "int f(int *q){ probe(q); return *q; }"},
    Case{"caller_test_is_evidence", "c", NUL, true,
         "static void note(void){}\nint f(int *q){ if(!q) note(); return *q; }"},
    // --- reference and pointer-to-pointer outputs, records, fields ---
    Case{"reference_output_null", "cpp", NUL, true,
         "static void get(int*& p){ p=nullptr; }\nint f(){ int v=0; int *p=&v; get(p); return *p; "
         "}"},
    Case{"reference_output_set", "cpp", NUL, false,
         "static int v;\nstatic void get(int*& p){ p=&v; }\n"
         "int f(){ int *p=nullptr; get(p); return *p; }"},
    Case{"pointer_output_null", "c", NUL, true,
         "static void get(int **pp){ *pp=0; }\nint f(void){ int v=0; int *p=&v; get(&p); "
         "return *p; }"},
    Case{"pointer_output_set", "c", NUL, false,
         "static int v;\nstatic void get(int **pp){ *pp=&v; }\n"
         "int f(void){ int *p=0; get(&p); return *p; }"},
    Case{"record_by_value", "c", "DIV_BY_ZERO", true,
         "struct S{int d;};\nstatic int use1(struct S s){ return 1/s.d; }\n"
         "int f(void){ struct S s; s.d=0; return use1(s); }"},
    Case{"record_by_value_is_a_copy", "c", "DIV_BY_ZERO", false,
         "struct S{int d;};\nstatic void zero(struct S s){ s.d=0; (void)s; }\n"
         "int f(void){ struct S s; s.d=2; zero(s); return 1/s.d; }"},
    Case{"field_cleared_by_callee", "c", NUL, true,
         "struct S{int *d;};\nstatic void clear(struct S *s){ s->d=0; }\n"
         "int f(struct S *s){ clear(s); return *s->d; }"},
    Case{"field_set_by_callee", "c", NUL, false,
         "struct S{int *d;};\nstatic int v;\nstatic void set(struct S *s){ s->d=&v; }\n"
         "int f(struct S *s){ s->d=0; set(s); return *s->d; }"},
    // --- allocation, release, escape ---
    Case{"returned_allocation_leaked", "c", "LEAK", true,
         DECLS "static int *make(void){ return malloc(4); }\nvoid f(void){ int *p=make(); "
               "if(p) *p=1; }"},
    Case{"returned_allocation_freed", "c", "LEAK", false,
         DECLS "static int *make(void){ return malloc(4); }\nvoid f(void){ int *p=make(); "
               "free(p); }"},
    Case{"callee_frees_argument", "c", "USE_AFTER_FREE", true,
         DECLS "static void drop(int *p){ free(p); }\nint f(void){ int *p=malloc(4); "
               "if(!p) return 0; *p=1; drop(p); return *p; }"},
    Case{"callee_frees_once", "c", HEAP "|LEAK", false,
         DECLS "static void drop(int *p){ free(p); }\nvoid f(void){ int *p=malloc(4); drop(p); }"},
    Case{"double_free_through_callee", "c", "DOUBLE_FREE", true,
         DECLS "static void drop(int *p){ free(p); }\nvoid f(void){ int *p=malloc(4); drop(p); "
               "free(p); }"},
    Case{"leak_inside_callee", "c", "LEAK", true,
         DECLS "static void work(void){ int *p=malloc(4); if(p) *p=1; }\nvoid f(void){ work(); }"},
    Case{"callee_stores_argument", "c", "LEAK", false,
         DECLS "static int *kept;\nstatic void keep(int *p){ kept=p; }\n"
               "void f(void){ int *p=malloc(4); keep(p); }\nint *g(void){ return kept; }"},
    Case{"varargs_keeps_ownership", "c", "LEAK", false,
         DECLS "static void take(int n,...){ (void)n; }\n"
               "void f(void){ int *p=malloc(4); take(1,p); }"},
    Case{"varargs_fixed_argument", "c", "DIV_BY_ZERO", true,
         "static int q(int d,...){ return 1/d; }\nint f(void){ return q(0,1,2); }"},
    // --- member functions, constructors, function pointers, dead locals ---
    Case{"method_reads_null_member", "cpp", NUL, true,
         "struct S{ int *p; int get(){ return *p; } };\n"
         "int f(){ S s; s.p=nullptr; return s.get(); }"},
    Case{"method_reads_set_member", "cpp", NUL, false,
         "static int v;\nstruct S{ int *p; int get(){ return *p; } };\n"
         "int f(){ S s; s.p=&v; return s.get(); }"},
    Case{"constructor_sets_null", "cpp", NUL, true,
         "struct S{ int *p; S():p(nullptr){} };\nint f(){ S s; return *s.p; }"},
    Case{"constructor_sets_address", "cpp", NUL, false,
         "static int v;\nstruct S{ int *p; S():p(&v){} };\nint f(){ S s; return *s.p; }"},
    Case{"destructor_releases", "cpp", "LEAK|" HEAP, false,
         "struct S{ int *p; S():p(new int(0)){} ~S(){ delete p; } };\n"
         "void f(){ S *s=new S(); delete s; }"},
    Case{"function_pointer_target", "c", NUL, true,
         "static int read(int *p){ return *p; }\n"
         "int f(void){ int (*fn)(int*)=read; return fn(0); }"},
    Case{"function_pointer_safe_target", "c", NUL, false,
         "static int skip(int *p){ (void)p; return 0; }\n"
         "int f(void){ int (*fn)(int*)=skip; return fn(0); }"},
    Case{"dead_local_returned", "c", "USE_AFTER_FREE|FORWARD_NULL|UNINIT_SCALAR", false,
         "static int *out(int *q){ return q; }\nint f(void){ int x=1; return *out(&x); }"},
    // --- globals ---
    Case{"const_global_divisor", "c", "DIV_BY_ZERO", true,
         "static const int d = 0;\nint f(void){ return 1/d; }"},
    Case{"const_global_nonzero", "c", "DIV_BY_ZERO", false,
         "static const int d = 4;\nint f(void){ return 1/d; }"},
    Case{"static_never_written", "c", "DIV_BY_ZERO", true,
         "static int d = 0;\nint f(void){ return 1/d; }"},
    Case{"static_written_elsewhere", "c", "DIV_BY_ZERO", false,
         "static int d = 0;\nvoid set(int v){ d=v; }\nint f(void){ return 1/d; }"},
    Case{"static_address_taken", "c", "DIV_BY_ZERO", false,
         "static int d = 0;\nint *get(void){ return &d; }\nint f(void){ return 1/d; }"},
    Case{"static_flag_is_not_dead_code", "c", DEAD, false,
         "static int debug = 0;\nextern void trace(void);\n"
         "int f(int x){ if(debug) trace(); return x; }"},
    Case{"global_set_then_callee_reads", "c", "DIV_BY_ZERO", true,
         "int g;\nstatic int q(void){ return 1/g; }\nint f(void){ g=0; return q(); }"},
    Case{"global_changed_by_callee", "c", "DIV_BY_ZERO", false,
         "int g;\nstatic void fix(void){ g=2; }\nint f(void){ g=0; fix(); return 1/g; }"},
    Case{"global_survives_reading_callee", "c", "DIV_BY_ZERO", true,
         "int g;\nstatic int see(void){ return g; }\nint f(void){ g=0; see(); return 1/g; }"},
    Case{"global_lost_to_unknown_code", "c", "DIV_BY_ZERO", false,
         "int g;\nextern void ext(void);\nint f(void){ g=0; ext(); return 1/g; }"},
    // --- loops with a decided bound ---
    Case{"loop_runs_to_the_end", "c", "DIV_BY_ZERO", true,
         "int f(void){ int i; int s=0; for(i=0;i<10;i++) s++; return 100/(s-10); }"},
    Case{"loop_runs_to_the_end_ok", "c", "DIV_BY_ZERO", false,
         "int f(void){ int i; int s=0; for(i=0;i<10;i++) s++; return 100/(s-9); }"},
    Case{"loop_initializes_all", "c", UNINIT, false,
         "int f(void){ int a[8]; int i; for(i=0;i<8;i++) a[i]=i; return a[7]; }"},
    Case{"loop_misses_one", "c", UNINIT, true,
         "int f(void){ int a[8]; int i; for(i=0;i<7;i++) a[i]=i; return a[7]; }"},
    Case{"long_loop_keeps_exit", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "int f(void){ int a[8]; int i; for(i=0;i<100000;i++) {} a[0]=0; return a[8]; }"},
    Case{"long_loop_monotone_counter", "c", "DIV_BY_ZERO|" DEAD, false,
         "int f(int n){ int i; int c=1; for(i=0;i<n;i++) c++; if(c<1) return 0; return 1/c; }"});

#define LIBC "#include <stdlib.h>\n#include <stdio.h>\n"

// Releases and allocations of T-92's checkers on the far side of a call.
KAGAMI_REVIEW_CASES(
    T88Release,
    Case{"callee_frees_a_local", "c", "INVALID_FREE", true,
         LIBC "static void drop(int *p){ free(p); }\nvoid f(void){ int x=0; drop(&x); }"},
    Case{"callee_frees_the_block", "c", "INVALID_FREE|DOUBLE_FREE|LEAK", false,
         LIBC "static void drop(int *p){ free(p); }\nvoid f(void){ drop(malloc(4)); }"},
    Case{"new_in_callee_freed", "cpp", "DELETE_MISMATCH", true,
         "#include <cstdlib>\nstatic int *make(){ return new int(0); }\n"
         "void f(){ int *p=make(); free(p); }"},
    Case{"new_in_callee_deleted", "cpp", "DELETE_MISMATCH|LEAK", false,
         "static int *make(){ return new int(0); }\nvoid f(){ int *p=make(); delete p; }"},
    Case{"stream_from_callee_left_open", "c", "RESOURCE_LEAK", true,
         LIBC "static FILE *make(void){ return fopen(\"a\",\"r\"); }\n"
              "void f(void){ FILE *p=make(); if(p) fgetc(p); }"},
    Case{"stream_closed_by_callee", "c", "RESOURCE_LEAK|DOUBLE_FREE|USE_AFTER_FREE|INVALID_FREE",
         false,
         LIBC "static void done(FILE *p){ fclose(p); }\n"
              "void f(void){ FILE *p=fopen(\"a\",\"r\"); if(p) done(p); }"},
    Case{"block_lost_by_realloc_in_callee", "c", "REALLOC_MISUSE", true,
         LIBC "static void grow(void){ char *p=malloc(4); if(!p) return; p=realloc(p,8); "
              "if(!p) return; free(p); }\nvoid f(void){ grow(); }"},
    Case{"field_lost_by_realloc_in_callee", "c", "REALLOC_MISUSE", true,
         LIBC "struct S{char *b;};\nstatic int grow(struct S *s){ s->b=realloc(s->b,8); "
              "if(!s->b) return 0; return 1; }\nint f(struct S *s){ return grow(s); }"},
    Case{"alloca_in_callee_is_no_leak", "c", "LEAK|RESOURCE_LEAK|INVALID_FREE", false,
         "static int work(void){ char *p=__builtin_alloca(8); p[0]=1; return p[0]; }\n"
         "int f(void){ return work(); }"});

// What a report may rest on: not on a value merely read from elsewhere, nor on
// what only a callee's test said.
KAGAMI_REVIEW_CASES(
    T88Proof,
    Case{"loop_that_did_not_run", "c", "SHIFT_PROBLEM", false,
         "extern int top;\nint f(void){ int i; for(i=0;i<=top;i++){} return 1 << top; }"},
    Case{"bound_the_function_tested", "c", "SHIFT_PROBLEM", true,
         "extern int top;\nint f(void){ if(top<0) return 1 << top; return 0; }"},
    Case{"index_a_callee_tested", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE", false,
         "static void put(char *p,int n){ if(n==8) p[n]=0; }\n"
         "void f(int n){ char b[8]; put(b,n); b[0]=0; }"},
    Case{"index_the_caller_passed", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE", true,
         "static void put(char *p,int n){ p[n]=0; }\nvoid f(void){ char b[8]; put(b,8); }"},
    Case{"arithmetic_on_a_field_a_callee_cleared", "c", "NULL_ARITH", false,
         "struct S{char *next; int n;};\nstatic void reset(struct S *s){ s->next=0; }\n"
         "char *f(struct S *s){ reset(s); if(s->n) return s->next + s->n; return 0; }"},
    Case{"arithmetic_on_an_own_null", "c", "NULL_ARITH", true,
         "char *f(int n){ char *p=0; return p + n; }"},
    Case{"predicate_holds_before_the_callee", "c", "NULL_RETURNS", false,
         "extern void* malloc(unsigned long long); extern int valid(const char*);\n"
         "static char first(char *p){ return p[0]; }\n"
         "int f(void){ char *p=malloc(4); if(valid(p)) return first(p); return 0; }"},
    Case{"unchecked_result_given_to_a_callee", "c", "NULL_RETURNS", true,
         "extern void* malloc(unsigned long long);\n"
         "static char first(char *p){ return p[0]; }\n"
         "int f(void){ char *p=malloc(4); return first(p); }"});

namespace {

const char* const kShared = "static int read(int *p){\n" // 1
                            "  return *p;\n"             // 2
                            "}\n"                        // 3
                            "int a(void){\n"             // 4
                            "  return read(0);\n"        // 5
                            "}\n"                        // 6
                            "int b(void){\n"             // 7
                            "  int *q = 0;\n"            // 8
                            "  return read(q);\n"        // 9
                            "}\n";                       // 10

} // namespace

TEST(T88, OneReportAtTheSinkWithItsCallChain) {
  const auto defects = analyzeSource(kShared);
  ASSERT_EQ(defects.size(), 1u) << describe(defects);
  const analysis::Defect& d = defects[0];
  EXPECT_EQ(d.function, "read");
  EXPECT_EQ(d.location.line, 2);
  const bool call = std::any_of(d.events.begin(), d.events.end(), [](const auto& e) {
    return e.kind == "call" && e.symbol == "read";
  });
  EXPECT_TRUE(call);
}

TEST(T88, FingerprintDoesNotDependOnTheCaller) {
  const std::string body = "static int read(int *p){ return *p; }\n";
  const auto one = analyzeSource(body + "int a(void){ return read(0); }\n");
  const auto other = analyzeSource(body + "int z(void){ int *q=0; return read(q); }\n");
  ASSERT_EQ(one.size(), 1u) << describe(one);
  ASSERT_EQ(other.size(), 1u) << describe(other);
  EXPECT_EQ(one[0].function, other[0].function);
  EXPECT_EQ(one[0].fingerprint, other[0].fingerprint);
}

TEST(T88, FunctionAloneKeepsUnknownParameters) {
  const auto defects = analyzeSource("static int read(int *p){ return *p; }\n"
                                     "int a(int *q){ return read(q); }\n");
  EXPECT_TRUE(defects.empty()) << describe(defects);
}

TEST(T88, ConditionsComeFromTheFunctionAlone) {
  const auto defects = analyzeSource("static int sign(int v){ if(v<0) return -1; return 1; }\n"
                                     "int a(void){ return sign(3); }\n"
                                     "int b(void){ return sign(7); }\n");
  EXPECT_TRUE(defects.empty()) << describe(defects);
}

TEST(T88, ConditionOfTheFunctionAloneStays) {
  const auto defects = analyzeSource("static int twice(int v){ int r=0; if(r) return -1; "
                                     "return v; }\n"
                                     "int a(void){ return twice(3); }\n");
  ASSERT_EQ(defects.size(), 1u) << describe(defects);
  EXPECT_EQ(defects[0].function, "twice");
}

TEST(T88, RunsAreIdentical) {
  const std::string src = std::string(DECLS) +
                          "static int *make(void){ return malloc(4); }\n"
                          "static void drop(int *p){ free(p); }\n"
                          "static int read(int *p){ return *p; }\n"
                          "int a(void){ int *p=make(); drop(p); return read(p); }\n"
                          "int b(void){ return read(0); }\n"
                          "void c(void){ make(); }\n";
  const auto first = analyzeSource(src);
  const auto second = analyzeSource(src);
  EXPECT_FALSE(first.empty());
  ASSERT_EQ(first.size(), second.size());
  for (size_t i = 0; i < first.size(); ++i) {
    EXPECT_EQ(first[i].checker.name, second[i].checker.name);
    EXPECT_EQ(first[i].function, second[i].function);
    EXPECT_EQ(first[i].location.line, second[i].location.line);
    EXPECT_EQ(first[i].events.size(), second[i].events.size());
  }
}
