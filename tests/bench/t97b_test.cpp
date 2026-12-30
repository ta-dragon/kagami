// T-97b: what a path does not show. Each silent case is a pattern that was
// reported on real code; its twin has the evidence and is reported.
#include "review/support.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long long); extern void free(void*); "                             \
  "extern void touch(void); extern void use(int); extern int flag, mode;\n"
#define NODE "struct node { struct node *prev, *next; int v; };\n"
#define NUL "FORWARD_NULL|DEREF_AFTER_NULL|NULL_RETURNS|NULL_ARITH"
#define UNINIT "UNINIT_SCALAR|UNINIT_PTR|UNINIT_MEMBER"
#define HEAP "USE_AFTER_FREE|DOUBLE_FREE"

KAGAMI_REVIEW_CASES(
    T97b,
    // --- container_of written by hand: an address, not an access ---
    Case{"container_of", "c", NUL, false,
         DECLS "struct rb { int red; };\nstruct hint { int addr; struct rb rb; };\n"
               "#define OFF(t, m) ((unsigned long)&((t*)0)->m)\n"
               "#define OF(p, t, m) ((t*)((char*)(__typeof__(((t*)0)->m)*){p} - OFF(t, m)))\n"
               "void f(struct rb *n){ free(OF(n, struct hint, rb)); }"},
    Case{"compound_literal_initializer", "c", NUL, true,
         "struct s { int a; };\n"
         "int f(void){ int *p = 0; struct s v = (struct s){*p}; return v.a; }"},
    // --- a test only a callee makes ---
    Case{"callee_test_then_comparison", "c", NUL, false,
         DECLS NODE "extern struct node *cur, *other;\n"
                    "static int num(struct node *b){ return b == 0 ? 0 : b->v; }\n"
                    "int f(void){ struct node *p = cur; int n = num(p);\n"
                    "  if (p == other) touch(); return n + p->v; }"},
    Case{"caller_test_then_use", "c", NUL, true,
         DECLS NODE "extern struct node *cur;\n"
                    "int f(void){ struct node *p = cur; if (p == 0) touch(); return p->v; }"},
    // --- the list may be empty: nothing shows that it is ---
    Case{"list_walk_then_head", "c", NUL, false,
         DECLS NODE "int f(struct node *head){ struct node *p;\n"
                    "  for (p = head; p; p = p->next) use(p->v); return head->v; }"},
    Case{"head_tested_then_used", "c", NUL, true,
         DECLS NODE "int f(struct node *head){ if (!head) touch(); return head->v; }"},
    Case{"set_in_loop_only", "c", "DIV_BY_ZERO", false,
         DECLS "int f(int n){ int d = 0, i; for (i = 0; i < n; i++) d = n; return 100 / d; }"},
    Case{"never_set_by_loop", "c", "DIV_BY_ZERO", true,
         DECLS "int f(int n){ int d = 0, i; for (i = 0; i < n; i++) touch(); return 100 / d; }"},
    // --- the same condition, twice, nothing written in between ---
    Case{"same_condition_twice", "c", NUL, false,
         DECLS "void f(int *p){ int *q = 0; if (flag & 2) q = p; touch(); if (flag & 2) *q = 1; }"},
    Case{"other_condition", "c", NUL, true,
         DECLS "void f(int *p){ int *q = 0; if (flag & 2) q = p; touch(); if (flag & 4) *q = 1; }"},
    Case{"condition_rewritten", "c", NUL, true,
         DECLS "void f(int *p){ int *q = 0; if (flag & 2) q = p; flag = mode;\n"
               "  if (flag & 2) *q = 1; }"},
    // --- unlinking an element moves the head off it ---
    Case{"unlink_then_head", "c", HEAP, false,
         DECLS NODE "static void del(struct node **head, struct node *n){\n"
                    "  if (n->prev != 0) n->prev->next = n->next; else *head = n->next; }\n"
                    "int f(struct node *head){ struct node *r = head; del(&head, r); free(r);\n"
                    "  return head->v; }"},
    Case{"free_head_then_read", "c", HEAP, true,
         DECLS NODE "int f(struct node *head){ struct node *r = head; free(r); return head->v; }"},
    // --- a flag set in a loop holds through widening ---
    Case{"flag_ends_loop", "c", HEAP, false,
         DECLS "void f(void){ void *p = malloc(8); int done = 0;\n"
               "  while (!done) { if (mode) { done = 1; free(p); } else touch(); } }"},
    Case{"flag_not_set", "c", HEAP, true,
         DECLS "void f(void){ void *p = malloc(8); int done = 0;\n"
               "  while (!done) { if (mode) free(p); else done = 1; } }"},
    // --- a cursor moved only to what was tested ---
    Case{"walk_to_last", "c", NUL, false,
         DECLS NODE "void f(struct node *first, struct node *item){ struct node *c = first;\n"
                    "  if (!c) return; while (c && c->next) c = c->next; c->next = item; }"},
    Case{"walk_past_last", "c", NUL, true,
         DECLS NODE "void f(struct node *first, struct node *item){ struct node *c = first;\n"
                    "  while (c) c = c->next; c->next = item; }"},
    Case{"skipping_blanks", "c", NUL, false,
         "static const char *skip(const char *in){\n"
         "  while (in && *in && *in <= 32) in++; return in; }\n"
         "int f(const char *v){ if (*v != '{') return 0; v = skip(v + 1); return *v == '}'; }"},
    Case{"skipping_from_maybe_null", "c", NUL, true,
         "static const char *skip(const char *in){\n"
         "  while (in && *in && *in <= 32) in++; return in; }\n"
         "int f(const char *v){ if (v) v++; v = skip(v); return *v == '}'; }"},
    // --- a switch over every enumerator has no other way ---
    Case{"all_enumerators", "c", UNINIT, false,
         "enum k { A, B };\n"
         "int f(enum k x){ int v; switch (x) { case A: v = 1; break; case B: v = 2; break; }\n"
         "  return v; }"},
    Case{"enumerator_missing", "c", UNINIT, true,
         "enum k { A, B, C };\n"
         "int f(enum k x){ int v; switch (x) { case A: v = 1; break; case B: v = 2; break; }\n"
         "  return v; }"},
    // --- a test the macro's author wrote ---
    Case{"macro_status_check", "c", "DEAD_ERROR_CHECK", false,
         "extern int step(void);\n#define TRY(r) do { if ((r) < 0) return (r); } while (0)\n"
         "int f(void){ int r = step(); if (r < 0) return r; TRY(r); return 0; }"},
    Case{"written_status_check", "c", "DEAD_ERROR_CHECK", true,
         "extern int step(void);\n"
         "int f(void){ int r = step(); if (r < 0) return r; if (r < 0) return r; return 0; }"},
    // --- an allocation handed to code that may check it ---
    Case{"handed_to_checker", "c", "NULL_RETURNS", false,
         DECLS "extern void verify(void*);\n"
               "void f(void){ int *p = malloc(4); verify(p); *p = 1; free(p); }"},
    Case{"not_handed", "c", "NULL_RETURNS", true,
         DECLS "void f(void){ int *p = malloc(4); touch(); *p = 1; free(p); }"},
    Case{"macro_bound_still_bounds", "c", "SHIFT_PROBLEM", false,
         "#define NEED(n) do { if ((n) < 8) (n) += 8; } while (0)\n"
         "unsigned long f(unsigned long c, int lc){ if (lc < 0) return 0;\n"
         "  NEED(lc); lc -= 8; return c >> lc; }"},
    Case{"shift_below_zero", "c", "SHIFT_PROBLEM", true,
         "unsigned long f(unsigned long c, int lc){ if (lc < 0) return 0;\n"
         "  lc -= 8; return c >> lc; }"},
    // --- the header of a loop a macro writes ---
    Case{
        "macro_for_without_step", "c", UNINIT "|DEAD_CODE", false,
        "#define LOWER(n, i) do { int h = (n); for (i = 0; i < h;) { if (i > 2) i++; else h = i; } "
        "} while (0)\n"
        "int f(int n){ int at; LOWER(n, at); return at; }"},
    Case{"macro_loop_leaves_unset", "c", UNINIT, true,
         "#define SCAN(n, at) do { int i; for (i = 0; i < (n);) { i++; } } while (0)\n"
         "int f(int n){ int at; SCAN(n, at); return at; }"},
    Case{"macro_counting_down", "c", "DEAD_CODE", false,
         "#define DOWN(i) for (i = 8; i--;)\n"
         "int f(void){ int i, n = 0; DOWN(i) n += i; return n; }"},
    Case{"macro_comparison_zero", "c", "DIV_BY_ZERO", false,
         "#define OVER(a, b, r) ((*r) = (a), (*r) *= (b), (b) != 0 && (*r) / (b) != (a))\n"
         "extern unsigned long size(void);\n"
         "long f(unsigned long n, long len){ unsigned long amt, s = size();\n"
         "  if (OVER(n, s, &amt)) return 0; return len / s; }"},
    Case{"written_comparison_zero", "c", "DIV_BY_ZERO", true,
         "extern unsigned long size(void);\n"
         "long f(long len){ unsigned long s = size(); if (s != 0) return 0; return len / s; }"},
    // --- an unsigned 64-bit value has no upper limit a range can say ---
    Case{
        "wrapping_difference", "c", "DEAD_ERROR_CHECK", false,
        "extern unsigned long long get(void);\n"
        "int f(unsigned long long at){ long long d = get() - at; if (d < 0) return 1; return 0; }"},
    Case{"above_the_signed_limit", "c", "DEAD_ERROR_CHECK", false,
         "int f(unsigned long long v){ if (v > (long long)(~0ULL >> 1)) return 1; return 0; }"},
    Case{"narrow_unsigned_is_not_negative", "c", "DEAD_ERROR_CHECK", true,
         "int f(unsigned v){ long long s = v; if (s < 0) return 1; return 0; }"},
    // --- a predicate that accepts the pointer ---
    Case{"predicate_accepts", "c", NUL, false,
         DECLS NODE "extern int alive(struct node *);\n"
                    "int f(struct node *n){ if (n != 0) use(1);\n"
                    "  if (alive(n) && n->v) return 1; return 0; }"},
    Case{"predicate_about_another", "c", NUL, true,
         DECLS NODE "extern int alive(struct node *);\n"
                    "int f(struct node *n, struct node *o){ if (n != 0) use(1);\n"
                    "  if (alive(o) && n->v) return 1; return 0; }"},
    // --- a new block is not a local array ---
    Case{"heap_is_no_local", "c", "LEAK", false,
         DECLS "void f(int n){ char small[16]; char *p = small;\n"
               "  if (n > 16) p = malloc(n); use(p[0] = 0); if (p != small) free(p); }"},
    Case{"heap_not_freed", "c", "LEAK", true,
         DECLS "void f(int n){ char small[16]; char *p = small;\n"
               "  if (n > 16) p = malloc(n); use(p[0] = 0); }"});
