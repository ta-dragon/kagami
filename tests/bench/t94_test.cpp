// docs/impl/0003 T-94: control flow and logic defects. For every detection one
// case that is reported and one where the corrected code is silent, and the
// intentional idioms that must stay silent.
#include "review/support.h"

#define LOCKS                                                                                      \
  "typedef struct { int x; } pthread_mutex_t;\n"                                                   \
  "int pthread_mutex_lock(pthread_mutex_t *);\n"                                                   \
  "int pthread_mutex_unlock(pthread_mutex_t *);\n"                                                 \
  "int pthread_mutex_init(pthread_mutex_t *, const void *);\n"                                     \
  "int pthread_mutex_trylock(pthread_mutex_t *);\n"                                                \
  "int work(void);\n"

#define IO "#include <assert.h>\n#include <stdio.h>\n#include <stdlib.h>\n"

// ---------------------------------------------------------------------------
// Infinite loops and recursion
// ---------------------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T94Loop,
    Case{"counter_moves_away", "c", "INFINITE_LOOP", true,
         "void use(int);\nvoid f(void){ for (long i = 0; i > -1; i++) use(1); }"},
    Case{"counter_reaches_bound", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(void){ for (long i = 0; i < 10; i++) use(1); }"},
    Case{"changes_cancel", "c", "INFINITE_LOOP", true,
         "#define N 90\nvoid use(int);\nvoid f(void){ for (int i = 0; i < N; i++) { use(2); i--; } "
         "}"},
    Case{"conditional_step_back", "c", "INFINITE_LOOP", false,
         "int c(void);\nvoid f(void){ for (int i = 0; i < 90; i++) { if (c()) i--; } }"},
    Case{
        "wraps_inside_range", "c", "INFINITE_LOOP", true,
        "void use(int);\nvoid f(void){ int i = 0; while (i >= 0) { use(i); i = (i + 1) % 256; } }"},
    Case{"wraps_past_bound", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(void){ int i = 0; while (i < 100) { use(i); i = (i + 1) % 256; } "
         "}"},
    Case{"do_wraps_with_break", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(void){ int i = 0; do { if (i == 10) break; use(i); "
         "i = (i + 1) % 256; } while (i >= 0); }"},
    Case{"forgotten_increment", "c", "INFINITE_LOOP", true,
         "void use(int);\nvoid f(int n){ int i = 0; while (i < n) { use(i); } }"},
    Case{"increment_present", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(int n){ int i = 0; while (i < n) { use(i); i++; } }"},
    Case{"narrow_counter", "c", "INFINITE_LOOP", true,
         "void use(int);\nvoid f(void){ for (unsigned char i = 0; i < 256; i++) use(i); }"},
    Case{"never_entered", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(void){ int k = 0; while (k > 0) use(k); }"},
    Case{"server_for", "c", "INFINITE_LOOP", false,
         "void serve(void);\nvoid f(void){ for (;;) serve(); }"},
    Case{"while_one_return", "c", "INFINITE_LOOP", false,
         "int next(void);\nint f(void){ while (1) { if (next()) return 1; } }"},
    Case{"do_while_one", "c", "INFINITE_LOOP", false,
         "void serve(void);\nvoid f(void){ int i = 0; do { serve(); i++; } while (1); }"},
    Case{"macro_condition", "c", "INFINITE_LOOP", false,
         "#define FOREVER 1\nvoid serve(void);\nvoid f(void){ while (FOREVER) serve(); }"},
    Case{"exit_call", "c", "INFINITE_LOOP", false,
         "#include <stdlib.h>\nint c(void);\nvoid f(void){ int k = 1; while (k) { if (c()) "
         "exit(0); } }"},
    Case{"longjmp_exit", "c", "INFINITE_LOOP", false,
         "#include <setjmp.h>\nint c(void); extern jmp_buf env;\nvoid f(void){ int k = 1; "
         "while (k) { if (c()) longjmp(env, 1); } }"},
    Case{"global_flag", "c", "INFINITE_LOOP", false,
         "int running = 1; void serve(void);\nvoid f(void){ while (running) serve(); }"},
    Case{"volatile_flag", "c", "INFINITE_LOOP", false,
         "void f(void){ volatile int done = 0; while (!done) {} }"},
    Case{"flag_set_through_pointer", "c", "INFINITE_LOOP", false,
         "void start(int *);\nvoid f(void){ int done = 0; start(&done); while (!done) {} }"},
    Case{"exit_in_inactive_branch", "c", "INFINITE_LOOP", false,
         "void use(int);\nvoid f(void){ int k = 1; while (k) { use(k);\n#ifdef STOP\n k = 0;\n"
         "#endif\n } }"});

KAGAMI_REVIEW_CASES(
    T94Recursion,
    Case{"no_base_case", "c", "UNBOUNDED_RECURSION", true,
         "void use(int);\nvoid f(int i){ use(i); f(i + 1); }"},
    Case{"base_case", "c", "UNBOUNDED_RECURSION", false,
         "void use(int);\nvoid f(int i){ use(i); if (i < 10) f(i + 1); }"},
    Case{"both_branches_recurse", "c", "UNBOUNDED_RECURSION", true,
         "int f(int i){ if (i > 0) return f(i - 1); else return f(i + 1); }"},
    Case{"one_branch_returns", "c", "UNBOUNDED_RECURSION", false,
         "int f(int i){ if (i > 0) return f(i - 1); else return 0; }"},
    Case{"short_circuit", "c", "UNBOUNDED_RECURSION", false,
         "int f(int i){ return i > 0 && f(i - 1); }"},
    Case{"leaves_by_exit", "c", "UNBOUNDED_RECURSION", false,
         "#include <stdlib.h>\nint c(void);\nvoid f(int i){ if (c()) exit(0); f(i + 1); }"},
    Case{"post_increment_passed_on", "c", "UNBOUNDED_RECURSION", true,
         "void use(int);\nint f(int n, int i){ if (i == n) return 0; use(i); return f(n, i++); }"},
    Case{"incremented_argument", "c", "UNBOUNDED_RECURSION", false,
         "void use(int);\nint f(int n, int i){ if (i == n) return 0; use(i); return f(n, ++i); }"},
    Case{"same_arguments_new_state", "c", "UNBOUNDED_RECURSION", false,
         "int poll(void);\nvoid f(int n){ if (poll()) f(n); }"},
    Case{"changed_before_call", "c", "UNBOUNDED_RECURSION", false,
         "void f(int n){ if (n) { n--; f(n); } }"});

// ---------------------------------------------------------------------------
// assert
// ---------------------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T94Assert,
    Case{"always_false_value", "c", "REACHABLE_ASSERT", true,
         IO "#define LIMIT 5\nvoid f(void){ int d; d = -1; d = LIMIT - 1; assert(d > LIMIT); }"},
    Case{"true_value", "c", "REACHABLE_ASSERT", false,
         IO "#define LIMIT 5\nvoid f(void){ int d; d = LIMIT + 1; assert(d > LIMIT); }"},
    Case{"assert_zero", "c", "REACHABLE_ASSERT", false,
         IO "void f(int n){ switch (n) { case 0: return; default: assert(0); } }"},
    Case{"assert_message", "cpp", "REACHABLE_ASSERT", false,
         IO "void f(){ assert(!\"not implemented\"); }"},
    Case{"set_in_loop", "c", "REACHABLE_ASSERT", false,
         IO "int c(int);\nvoid f(void){ int ok = 0; for (int i = 0; i < 9; i++) if (c(i)) ok = 1; "
            "assert(ok); }"},
    Case{"set_in_branch", "c", "REACHABLE_ASSERT", false,
         IO "void f(int n){ int ok = 0; if (n) { ok = 1; } assert(ok); }"},
    Case{"set_by_callee", "c", "REACHABLE_ASSERT", false,
         IO "void get(int *);\nvoid f(void){ int ok = 0; get(&ok); assert(ok); }"},
    Case{"input_unchecked", "c", "REACHABLE_ASSERT", true,
         IO "void f(void){ char b[32]; int d = 7; if (fgets(b, sizeof b, stdin)) d = atoi(b); "
            "assert(d > 5); }"},
    Case{"input_checked", "c", "REACHABLE_ASSERT", false,
         IO "void f(void){ char b[32]; int d = 7; if (fgets(b, sizeof b, stdin)) d = atoi(b); "
            "if (d <= 5) return; assert(d > 5); }"},
    Case{"input_scanf", "c", "REACHABLE_ASSERT", true,
         IO "void f(void){ int n; if (scanf(\"%d\", &n) != 1) return; assert(n < 100); }"},
    Case{"number_from_own_text", "c", "REACHABLE_ASSERT", false,
         IO "void f(void){ int d = atoi(\"12\"); assert(d > 5); }"},
    Case{"parameter", "c", "REACHABLE_ASSERT", false, IO "void f(int d){ assert(d > 5); }"});

// ---------------------------------------------------------------------------
// switch
// ---------------------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T94Switch,
    Case{"one_missing_break", "c", "MISSING_BREAK", true,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 0: p(0);\ncase 1: p(1); break;\n"
         "case 2: p(2); break;\ndefault: p(9); break; } }"},
    Case{"all_breaks", "c", "MISSING_BREAK", false,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 0: p(0); break;\ncase 1: p(1); break;\n"
         "case 2: p(2); break;\ndefault: p(9); break; } }"},
    Case{"overwritten_value", "c", "MISSING_BREAK", true,
         "void p(int);\nvoid f(int x){ int v = 0; switch (x) {\ncase 0: v = 1;\ncase 1: v = 2; "
         "break;\n} p(v); }"},
    Case{"fallthrough_comment", "c", "MISSING_BREAK", false,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 0: p(0);\n/* fall through */\n"
         "case 1: p(1); break;\ncase 2: p(2); break;\ndefault: p(9); break; } }"},
    Case{"fallthrough_attribute", "cpp", "MISSING_BREAK", false,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 0: p(0); [[fallthrough]];\n"
         "case 1: p(1); break;\ncase 2: p(2); break;\ndefault: p(9); break; } }"},
    Case{"shared_labels", "c", "MISSING_BREAK", false,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 0:\ncase 1: p(1); break;\n"
         "case 2: p(2); break;\ndefault: p(9); break; } }"},
    Case{"returns_and_noreturn", "c", "MISSING_BREAK", false,
         "#include <stdlib.h>\nvoid p(int);\nint f(int x){ switch (x) {\ncase 0: return 1;\n"
         "case 1: abort();\ncase 2: if (x) return 2; else return 3;\ndefault: p(9); } return 0; }"},
    Case{"several_fall_throughs_are_a_style", "c", "MISSING_BREAK", false,
         "void p(int);\nvoid f(int x){ switch (x) {\ncase 3: p(3);\ncase 2: p(2);\n"
         "case 1: p(1); break;\ncase 0: p(0); break;\ndefault: break; } }"},
    Case{"missing_default", "c", "MISSING_DEFAULT", true,
         "#include <stdlib.h>\nvoid p(const char *);\nvoid f(void){ const char *s = \"?\"; "
         "int x; x = rand() % 3; switch (x) { case 0: s = \"a\"; break; case 1: s = \"b\"; "
         "break; } p(s); }"},
    Case{"with_default", "c", "MISSING_DEFAULT", false,
         "#include <stdlib.h>\nvoid p(const char *);\nvoid f(void){ const char *s = \"?\"; "
         "int x; x = rand() % 3; switch (x) { case 0: s = \"a\"; break; default: s = \"b\"; "
         "break; } p(s); }"},
    Case{"all_values_covered", "c", "MISSING_DEFAULT", false,
         "void p(int);\nvoid f(unsigned n){ int s = 0; switch (n % 2) { case 0: s = 1; break; "
         "case 1: s = 2; break; } p(s); }"},
    Case{"unknown_range", "c", "MISSING_DEFAULT", false,
         "void p(int);\nvoid f(int n){ int s = 0; switch (n) { case 0: s = 1; break; } p(s); }"});

// ---------------------------------------------------------------------------
// Statements
// ---------------------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T94Statement,
    Case{"if_semicolon", "c", "MISLEADING_BLOCK", true,
         "void p(void);\nvoid f(int x){ if (x == 0);\n  { p(); } }"},
    Case{"if_block", "c", "MISLEADING_BLOCK", false,
         "void p(void);\nvoid f(int x){ if (x == 0)\n  { p(); } }"},
    Case{"for_semicolon", "c", "MISLEADING_BLOCK", true,
         "void p(int);\nvoid f(void){ int i; for (i = 0; i < 9; i++);\n  { p(i); } }"},
    Case{"empty_loop_on_purpose", "c", "MISLEADING_BLOCK", false,
         "int next(void);\nvoid p(void);\nvoid f(void){ while (next());\n  p(); }"},
    Case{"empty_macro", "c", "MISLEADING_BLOCK", false,
         "#define LOG()\nvoid f(int x){ if (x) LOG(); }"},
    Case{"return_then_more_on_one_line", "c", "MISLEADING_BLOCK", false,
         "int f(int x){ if (x) return 1; return 0; }"},
    Case{"two_on_one_line", "c", "MISLEADING_BLOCK", true,
         "void p(int);\nvoid f(int x){ int y = 0;\n  if (x == 0) p(1); y = 1;\n  p(y); }"},
    Case{"densely_written", "c", "MISLEADING_BLOCK", false,
         "int f(const int* p){ int n = 0; while (*p) p++; n = *p;\n"
         "  n++; if (n) n--; n += 2;\n  if (n) n--; n += 3; n *= 2;\n  return n; }"},
    Case{"indented_as_guarded", "c", "MISLEADING_BLOCK", true,
         "void p(int);\nvoid f(int x){\n  if (x)\n    p(1);\n    p(2);\n}"},
    Case{"indented_as_it_runs", "c", "MISLEADING_BLOCK", false,
         "void p(int);\nvoid f(int x){\n  if (x)\n    p(1);\n  p(2);\n}"},
    Case{"compact_break", "c", "MISLEADING_BLOCK", false,
         "void p(int);\nvoid f(int x){ while (x--) { if (x == 2) p(1); break; } }"},
    Case{"do_while_zero_macro", "c", "MISLEADING_BLOCK|OPERATOR_MISUSE|TAUTOLOGICAL_EXPR", false,
         "void p(int);\n#define TWICE(v) do { p(v); p(v); } while (0)\n"
         "void f(int x){ if (x) TWICE(1); else TWICE(2); }"},
    Case{
        "function_compared_with_null", "c", "OPERATOR_MISUSE", true,
        "static int ready(void){ return 0; }\nvoid p(void);\nvoid f(void){ if (ready == 0) p(); }"},
    Case{"function_called", "c", "OPERATOR_MISUSE", false,
         "static int ready(void){ return 0; }\nvoid p(void);\nvoid f(void){ if (ready() == 0) p(); "
         "}"},
    Case{"weak_symbol_test", "c", "OPERATOR_MISUSE", false,
         "extern void hook(void) __attribute__((weak));\nvoid f(void){ if (hook) hook(); }"},
    Case{"assignment_in_condition", "c", "OPERATOR_MISUSE", true,
         "void p(void);\nvoid f(int x){ if (x = 5) p(); }"},
    Case{"comparison_in_condition", "c", "OPERATOR_MISUSE", false,
         "void p(void);\nvoid f(int x){ if (x == 5) p(); }"},
    Case{"assign_and_test", "c", "OPERATOR_MISUSE", false,
         "int next(void);\nvoid p(int);\nvoid f(void){ int c; while ((c = next()) != 0) p(c); }"},
    Case{"comparison_statement", "c", "OPERATOR_MISUSE", true,
         "void p(int);\nvoid f(int x){ x == 5; p(x); }"},
    Case{"assignment_statement", "c", "OPERATOR_MISUSE", false,
         "void p(int);\nvoid f(int x){ x = 5; p(x); }"},
    Case{"statement_expression_value", "c", "OPERATOR_MISUSE", false,
         "void p(int);\nvoid f(int x){ p(({ int y = x; y == 1; })); }"},
    Case{"same_operands", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(int x){ if (x == x) p(); }"},
    Case{"different_operands", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(int x, int y){ if (x == y) p(); }"},
    Case{"nan_test", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(double x){ if (x != x) p(); }"},
    Case{"value_minus_one", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(void){ int n = 30; if (n == n - 1) p(); }"},
    Case{"or_of_two_differences", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(int x){ if (x != 1 || x != 2) p(); }"},
    Case{"and_of_two_differences", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(int x){ if (x != 1 && x != 2) p(); }"},
    Case{"empty_interval", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(int x){ if (x < 5 && x > 10) p(); }"},
    Case{"real_interval", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(int x){ if (x > 5 && x < 10) p(); }"},
    Case{"mask_never_matches", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(int x){ if ((x & 0x0f) == 0x10) p(); }"},
    Case{"mask_matches", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(int x){ if ((x & 0xf0) == 0x10) p(); }"},
    Case{"unsigned_below_zero", "c", "TAUTOLOGICAL_EXPR", true,
         "int f(unsigned u){ return u < 0; }"},
    Case{"left_to_dead_error_check", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(unsigned u){ if (u < 0) p(); }"},
    Case{"unsigned_error_check", "c", "DEAD_ERROR_CHECK", true,
         "int f(unsigned len){ if (len < 0) return -1; return 0; }"},
    Case{"signed_error_check", "c", "DEAD_ERROR_CHECK", false,
         "int f(int len){ if (len < 0) return -1; return 0; }"},
    Case{"signed_below_zero", "c", "TAUTOLOGICAL_EXPR", false,
         "void p(void);\nvoid f(int u){ if (u < 0) p(); }"},
    Case{"int_below_int_min", "c", "TAUTOLOGICAL_EXPR", true,
         "#include <limits.h>\nint f(int n){ return n < INT_MIN; }"},
    Case{"long_below_int_min", "c", "TAUTOLOGICAL_EXPR", false,
         "#include <limits.h>\nint f(long n){ return n < INT_MIN; }"},
    Case{"two_literals", "c", "TAUTOLOGICAL_EXPR", true,
         "void p(void);\nvoid f(void){ if (2 == 3) p(); }"},
    Case{"configuration_macros", "c", "TAUTOLOGICAL_EXPR", false,
         "#define VERSION 3\n#define DEBUG 0\nvoid p(void);\nvoid f(void){ if (VERSION == 3) p(); "
         "if (DEBUG) p(); if (sizeof(long) == 8) p(); }"},
    Case{"macro_of_equal_arguments", "c", "TAUTOLOGICAL_EXPR", false,
         "#define MAX(a, b) ((a) > (b) ? (a) : (b))\nint f(int x){ return MAX(x, x); }"},
    Case{"template_unsigned", "cpp", "TAUTOLOGICAL_EXPR", false,
         "template<class T> bool negative(T v){ return v < 0; }\n"
         "bool f(unsigned u){ return negative(u); }"});

// ---------------------------------------------------------------------------
// Values never read, locks
// ---------------------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T94Store,
    Case{"reset_to_zero_float", "c", "REDUNDANT_ASSIGNMENT", false,
         "double g(void);\ndouble f(void){ double d; d = 0.0; d = g(); return d; }"},
    Case{"overwritten", "c", "REDUNDANT_ASSIGNMENT", true,
         "void p(int);\nvoid f(void){ int d; d = 5; d = 10; p(d); }"},
    Case{"read_between", "c", "REDUNDANT_ASSIGNMENT", false,
         "void p(int);\nvoid f(void){ int d; d = 5; p(d); d = 10; p(d); }"},
    Case{"overwritten_on_one_path", "c", "REDUNDANT_ASSIGNMENT", true,
         "void p(int);\nvoid f(int n){ int d; d = n + 2; if (n) { d = 1; p(d); } }"},
    Case{"trailing_update", "c", "REDUNDANT_ASSIGNMENT", false,
         "void p(int);\nvoid f(int n){ int d = n; p(d); d = d + 2; }"},
    Case{"read_next_iteration", "c", "REDUNDANT_ASSIGNMENT", false,
         "void p(int);\nvoid f(int n){ int last = 1; for (int i = 0; i < n; i++) { p(last); "
         "last = i; } }"},
    Case{"defensive_initialiser_and_reset", "c", "REDUNDANT_ASSIGNMENT", false,
         "#include <stdlib.h>\nvoid p(int);\nvoid f(int n){ int d = 0; char *s = malloc(4); "
         "d = n; p(d); free(s); s = 0; d = -1; }"},
    Case{"read_in_disabled_code", "c", "REDUNDANT_ASSIGNMENT", false,
         "void p(int);\nvoid f(int n){ int d; d = n; p(d); d = n + 1;\n#ifdef TRACE\n p(d);\n"
         "#endif\n }"},
    Case{"read_by_assert", "c", "REDUNDANT_ASSIGNMENT", false,
         "#define NDEBUG\n#include <assert.h>\nvoid p(int);\nvoid f(int n){ int d; d = n; p(d); "
         "d = n + 1; assert(d > 0); }"},
    Case{"address_taken", "c", "REDUNDANT_ASSIGNMENT", false,
         "void p(int *);\nvoid f(void){ int d; d = 5; p(&d); d = 10; p(&d); }"},
    Case{"bound_to_reference", "cpp", "REDUNDANT_ASSIGNMENT", false,
         "void keep(int &);\nvoid use();\nvoid f(){ int d = 1; keep(d); d = 7; use(); }"});

KAGAMI_REVIEW_CASES(
    T94Lock,
    Case{"locked_twice", "c", "LOCK_MISUSE", true,
         LOCKS "pthread_mutex_t m;\nvoid f(void){ pthread_mutex_lock(&m); "
               "pthread_mutex_lock(&m); pthread_mutex_unlock(&m); }"},
    Case{"locked_once", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nvoid f(void){ pthread_mutex_lock(&m); "
               "pthread_mutex_unlock(&m); pthread_mutex_lock(&m); pthread_mutex_unlock(&m); }"},
    Case{"unlocked_twice", "c", "LOCK_MISUSE", true,
         LOCKS "pthread_mutex_t m;\nvoid f(void){ pthread_mutex_lock(&m); "
               "pthread_mutex_unlock(&m); pthread_mutex_unlock(&m); }"},
    Case{"never_locked", "c", "LOCK_MISUSE", true,
         LOCKS "void f(void){ pthread_mutex_t m; pthread_mutex_init(&m, 0); "
               "pthread_mutex_unlock(&m); }"},
    Case{"callers_lock", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nvoid f(void){ work(); pthread_mutex_unlock(&m); }"},
    Case{"held_on_error_return", "c", "LOCK_MISUSE", true,
         LOCKS "pthread_mutex_t m;\nint f(void){ pthread_mutex_lock(&m); if (work()) return -1; "
               "pthread_mutex_unlock(&m); return 0; }"},
    Case{"released_on_every_return", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nint f(void){ pthread_mutex_lock(&m); if (work()) { "
               "pthread_mutex_unlock(&m); return -1; } pthread_mutex_unlock(&m); return 0; }"},
    Case{"acquire_wrapper", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nint f(void){ pthread_mutex_lock(&m); if (work()) { "
               "pthread_mutex_unlock(&m); return -1; } return 0; }"},
    Case{"correlated_branches", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nvoid f(int n){ if (n) pthread_mutex_lock(&m); work(); "
               "if (n) pthread_mutex_unlock(&m); }"},
    Case{"lock_that_failed", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nint f(void){ int r = pthread_mutex_lock(&m); if (r != 0) "
               "return 0; work(); pthread_mutex_unlock(&m); return 0; }"},
    Case{"trylock", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m;\nvoid f(void){ if (pthread_mutex_trylock(&m)) "
               "pthread_mutex_lock(&m); pthread_mutex_unlock(&m); }"},
    Case{"one_lock_per_element", "c", "LOCK_MISUSE", false,
         LOCKS "pthread_mutex_t m[4];\nvoid f(void){ for (int i = 0; i < 4; i++) "
               "pthread_mutex_lock(&m[i]); for (int i = 0; i < 4; i++) "
               "pthread_mutex_unlock(&m[i]); }"});

TEST(T94, UnusedVariableCarriesItsCwe) {
  const auto found = analyzeSource("void f(void){ int d; d = 5; }\n");
  const bool tagged = std::any_of(found.begin(), found.end(), [](const analysis::Defect& d) {
    return d.checker.name == "UNUSED_VARIABLE" && !d.taxonomy.cwe.empty() &&
           d.taxonomy.cwe.front() == 563;
  });
  EXPECT_TRUE(tagged) << describe(found);
}
