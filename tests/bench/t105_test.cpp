// T-105: wrong reports on correct programs. Each silent case shows one cause;
// its twin is close to it, defective, and still reported.
#include "review/support.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long long); extern void free(void*); "                             \
  "extern void abort(void); extern int get(void); extern void use(int);\n"
#define NODE "struct node { struct node *next, *prev; };\n"
#define NUL "FORWARD_NULL|DEREF_AFTER_NULL"
#define OVER "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE"

#define TWO                                                                                        \
  DECLS NODE "static void drop(struct node **head){ struct node *n = (*head)->next;\n"             \
             "  if (n == *head) { free(*head); *head = 0; }\n"                                     \
             "  else { struct node *l = (*head)->prev; n->prev = l; l->next = n; free(*head);\n"   \
             "    *head = n; } }\n"                                                                \
             "static struct node *get2(void){ struct node *a = malloc(sizeof *a);\n"               \
             "  struct node *b = malloc(sizeof *b); if (!a || !b) abort();\n"

KAGAMI_REVIEW_CASES(
    T105Blocks,
    // Two blocks that are both allocated are two blocks: the ring of two is
    // not taken for a ring of one.
    Case{"ring_of_two", "c", NUL, false,
         TWO "  a->next = b; a->prev = b; b->next = a; b->prev = a; return b; }\n"
             "void f(void){ struct node *s = get2(); drop(&s); drop(&s); }"},
    Case{"ring_of_one", "c", NUL, true,
         TWO "  a->next = a; a->prev = a; free(b); return a; }\n"
             "void f(void){ struct node *s = get2(); drop(&s); drop(&s); }"},
    // --- more nodes from one site than are told apart: not a leak ---
    Case{"list_freed_by_walking", "c", "LEAK", false,
         DECLS NODE "static struct node *add(struct node *h){ struct node *n = malloc(sizeof *n);\n"
                    "  if (!n) abort(); n->next = h; return n; }\n"
                    "void f(void){ struct node *h = 0; h = add(h); h = add(h); h = add(h);\n"
                    "  while (h) { struct node *t = h->next; free(h); h = t; } }"},
    Case{"list_never_freed", "c", "LEAK", true,
         DECLS NODE "static struct node *add(struct node *h){ struct node *n = malloc(sizeof *n);\n"
                    "  if (!n) abort(); n->next = h; return n; }\n"
                    "void f(void){ struct node *h = 0; h = add(h); h = add(h); h = add(h);\n"
                    "  use(h != 0); }"});

#define STOP(c)                                                                                    \
  "static void stop(int x){ ((void)sizeof(x), __extension__ ({ if (" c ") ; else abort(); })); "   \
                                                                       "}\n"

KAGAMI_REVIEW_CASES(
    T105Noreturn,
    // `assert(0)` as glibc spells it does not return.
    Case{"statement_expression_aborts", "c", OVER, false,
         DECLS STOP("0") "void f(int p){ char t[3] = {0}; if (p < 0 || p > 3) return;\n"
                         "  if (p == 3) stop(p); use(t[p]); }"},
    Case{"statement_expression_may_return", "c", OVER, true,
         DECLS STOP("get()") "void f(int p){ char t[3] = {0}; if (p < 0 || p > 3) return;\n"
                             "  if (p == 3) stop(p); use(t[p]); }"});

#define ABS                                                                                        \
  "extern int abs(int); extern double sqrt(double); extern int get(void); extern void use(int);\n"

KAGAMI_REVIEW_CASES(
    T105Absolute,
    // A bound on `abs(x)` bounds x on both sides.
    Case{"absolute_below_root", "c", "INTEGER_OVERFLOW", false,
         ABS "void f(void){ int d = get();\n"
             "  if (d > -2147483647 && abs(d) < (long)sqrt((double)2147483647)) use(d * d); }"},
    Case{"absolute_below_a_wide_bound", "c", "INTEGER_OVERFLOW", true,
         ABS "void f(void){ int d = 100000;\n"
             "  if (abs(d) < (long)sqrt((double)2147483647) * 3) use(d * d); }"});

KAGAMI_REVIEW_CASES(
    T105Sums,
    // `o + 3 <= n` bounds o.
    Case{"tested_sum_bounds_the_part", "c", OVER, false,
         "extern int get(void); extern void use(int);\n"
         "void f(void){ char b[8] = {0}; unsigned o = get(); if (o + 3 > 8 || o > 100) return;\n"
         "  use(b[o + 2]); }"},
    Case{"tested_sum_one_short", "c", OVER, true,
         "extern void use(int);\n"
         "static void g(const char *b, unsigned o){ if (o + 3 > 9) return; use(b[o + 2]); }\n"
         "void f(void){ char b[8] = {0}; g(b, 6); }"},
    // An index that can only be one number is that element.
    Case{"only_one_index", "c", OVER, false,
         DECLS "void f(int n){ if (n < 1) n = 1; if (n - 1 <= 0) { char *s = malloc(n);\n"
               "  if (!s) return; s[n - 1] = 0; int i = 0; while (s[i]) i++; use(i); free(s); } }"},
    Case{"only_one_index_not_terminated", "c", OVER, true,
         DECLS
         "void f(int n){ if (n < 1) n = 1; if (n - 1 <= 0) { char *s = malloc(n);\n"
         "  if (!s) return; s[n - 1] = 'x'; int i = 0; while (s[i]) i++; use(i); free(s); } }"});

#define SCAN                                                                                       \
  "extern int get(void); extern void use(int);\n"                                                  \
  "static int back(const char *s){ while (*s != '\\0') s--; return *s; }\n"

KAGAMI_REVIEW_CASES(
    T105Terminator,
    // A character that is not NUL is not the one where the NUL was written.
    Case{"backward_to_the_terminator", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         SCAN "void f(void){ int n = get(); if (n < 1) n = 1; char *s = __builtin_alloca(n);\n"
              "  s[0] = '\\0'; use(back(s + n - 1)); }"},
    Case{"backward_without_a_terminator", "c", "BACKWARD_BUFFER_OVERFLOW", true,
         SCAN "void f(void){ int n = get(); if (n < 1) n = 1; char *s = __builtin_alloca(n);\n"
              "  s[0] = 'x'; use(back(s + n - 1)); }"});
