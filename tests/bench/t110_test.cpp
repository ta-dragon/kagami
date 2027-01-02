// T-110: what a call that is cut short had found, equalities across the
// generalisation of a loop, locals whose declaration is jumped over, and
// verdicts on conditions of a truncated function. Each silent case is the twin
// of a reported one.
#include "review/support.h"

#define HEAD                                                                                       \
  "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t); extern void* realloc(void*, "        \
  "size_t);\nextern void free(void*); extern void use(int); extern void usep(void*); extern int "  \
  "next(int);\n"
// Each test doubles the states of the callee: far more than it may keep.
#define TWIGS                                                                                      \
  "if (k == 0) r += 1; if (k == 1) r += 2; if (k == 2) r += 3; if (k == 3) r += 4;\n"              \
  "if (k == 4) r += 5; if (k == 5) r += 6; if (k == 6) r += 7; if (k == 7) r += 8;\n"              \
  "if (k == 8) r += 9; if (k == 9) r += 10; if (k == 10) r += 11; if (k == 11) r += 12;\n"
#define BOX HEAD "struct C { char* store; unsigned size; };\n"

#define ARRAY "FORWARD_BUFFER_OVERFLOW"
#define NUL "NULL_RETURNS|FORWARD_NULL"
#define UAF "USE_AFTER_FREE"
#define UNINIT "UNINIT_SCALAR|UNINIT_PTR"

KAGAMI_REVIEW_CASES(
    T110,
    // --- a call that is cut short ---
    Case{"defect_behind_the_branches", "c", ARRAY, true,
         HEAD "static int g(int i, int k){ int a[4] = {0}; int r = 0;\n" TWIGS
              "  return a[i] + r; }\n"
              "int f(int k){ return g(7, k); }"},
    Case{"index_inside_behind_the_branches", "c", ARRAY, false,
         HEAD "static int g(int i, int k){ int a[4] = {0}; int r = 0;\n" TWIGS
              "  return a[i] + r; }\n"
              "int f(int k){ return g(3, k); }"},
    Case{"null_argument_behind_the_branches", "c", NUL, true,
         HEAD "static int g(int* p, int k){ int r = 0;\n" TWIGS "  return *p + r; }\n"
              "int f(int k){ return g(0, k); }"},
    Case{"argument_behind_the_branches", "c", NUL, false,
         HEAD "static int g(int* p, int k){ int r = 0;\n" TWIGS "  return *p + r; }\n"
              "int f(int k){ int v = 1; return g(&v, k); }"},
    // What a cut call would have done is not known to the caller.
    Case{"cut_call_says_nothing_to_the_caller", "c", NUL, false,
         HEAD "static void g(int** out, int k){ static int v; int r = 0;\n" TWIGS
              "  *out = r > 100 ? 0 : &v; }\n"
              "int f(int k){ int* p = 0; g(&p, k); return *p; }"},
    // --- equalities survive a loop that is generalised ---
    Case{"alias_into_a_late_iteration", "c", UAF, true,
         BOX "void f(struct C* c, unsigned n, char* out){ char* data = c->store; unsigned i;\n"
             "  for (i = 0; i < n; i++) { *out++ = 0;\n"
             "    if (i > 5) { c->store = realloc(c->store, n); data[0] = 1; return; } } }"},
    Case{"alias_read_again_in_a_late_iteration", "c", UAF, false,
         BOX
         "void f(struct C* c, unsigned n, char* out){ char* data = c->store; unsigned i;\n"
         "  for (i = 0; i < n; i++) { *out++ = 0;\n"
         "    if (i > 5) { c->store = realloc(c->store, n); data = c->store; data[0] = 1; return; "
         "} } }"},
    Case{"alias_of_a_member_the_loop_replaces", "c", UAF, false,
         BOX "void f(struct C* c, unsigned n, char* other){ char* data = c->store; unsigned i;\n"
             "  for (i = 0; i < 100; i++) { c->store = other; }\n"
             "  free(c->store); data[0] = 1; }"},
    Case{"alias_after_a_loop_that_always_runs", "c", UAF, true,
         BOX "void f(struct C* c, unsigned n){ char* data = c->store; struct C d; unsigned i;\n"
             "  for (i = 0; i < 1000; i++) { d.size = i; }\n"
             "  c->store = realloc(c->store, n); data[0] = 1; }"},
    Case{"alias_cleared_after_a_loop_that_always_runs", "c", UAF, false,
         BOX "void f(struct C* c, unsigned n, char* other){ char* data = c->store; struct C d;\n"
             "  unsigned i; for (i = 0; i < 1000; i++) { d.size = i; }\n"
             "  c->store = realloc(c->store, n); data = other; data[0] = 1; }"},
    // --- declarations that are jumped over ---
    Case{"goto_past_an_initialiser", "c", UNINIT, true,
         HEAD "void f(int c){ if (c) goto next; int x = 0; use(x); next: use(x); }"},
    Case{"initialiser_before_the_goto", "c", UNINIT, false,
         HEAD "void f(int c){ int x = 0; if (c) goto next; use(x); next: use(x); }"},
    Case{"goto_past_a_pointer", "c", UNINIT, true,
         HEAD "void f(int n){ if (n) goto out; char* p = 0; usep(p); out: free(p); }"},
    Case{"goto_out_of_a_loop_body", "c", UNINIT, true,
         HEAD "void f(int n){ int i; for (i = 0; i < n; i++) {\n"
              "  if (next(i)) goto skip; char* p = malloc(4); usep(p);\n"
              "skip: free(p); } }"},
    Case{"declaration_not_used_behind_the_label", "c", UNINIT, false,
         HEAD "void f(int c){ if (c) goto next; { int x = 0; use(x); } next: use(c); }"},
    Case{"switch_past_an_initialiser", "c", UNINIT, true,
         HEAD "void f(int c){ switch (c) { int x = 3; case 1: use(x); break; default: break; } }"},
    Case{"declared_before_the_switch", "c", UNINIT, false,
         HEAD "void f(int c){ int x = 3; switch (c) { case 1: use(x); break; default: break; } }"},
    Case{"declared_in_a_case_used_in_the_next", "c", UNINIT, true,
         HEAD "void f(int c){ switch (c) { case 0: ; int x = 3; use(x); break;\n"
              "  case 1: use(x); break; } }"},
    Case{"static_in_a_switch", "c", UNINIT, false,
         HEAD "void f(int c){ switch (c) { static int x; case 1: use(x); break; } }"},
    Case{"goto_past_in_a_callee", "c", UNINIT, true,
         HEAD "static void g(int c){ if (c) goto next; int x = 0; use(x); next: use(x); }\n"
              "void f(int c){ g(c); }"});

// A verdict that rests on the statements before the condition, in a function
// explored only in part.
#define FORKS "if (next(a)) a += 1; else a += 2;\n"
#define FORKS8 FORKS FORKS FORKS FORKS FORKS FORKS FORKS FORKS
#define MANY "int a = 0;\nfor (int i = 0; i < 100; i++) {\n" FORKS8 FORKS8 FORKS8 "}\nreturn a; }"

KAGAMI_REVIEW_CASES(
    T110Conditions,
    Case{"compared_with_what_was_just_stored", "c", "DEAD_ERROR_CHECK", true,
         HEAD "int f(size_t n, size_t* out){ *out = n; if (n > *out) return -2;\n" MANY},
    Case{"compared_with_what_a_call_may_change", "c", "DEAD_ERROR_CHECK", false,
         HEAD "int f(size_t n, size_t* out){ *out = n; usep(out); if (n > *out) return -2;\n" MANY},
    Case{"switched_off_by_a_constant", "c", "DEAD_ERROR_CHECK", false,
         HEAD "int f(size_t n){ if (0 && n > 4) return -2;\n" MANY},
    Case{"rests_on_a_path", "c", "DEAD_ERROR_CHECK", false,
         HEAD "int f(int c){ int r = 0; if (c > 100) r = next(c); if (r != 0) return -2;\n" MANY});
