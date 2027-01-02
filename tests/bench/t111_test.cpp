// T-111: null arguments of the memory and string functions, what the unit's own
// code says may be null, and allocators known from their declaration. Each
// silent case is the twin of a reported one.
#include "review/support.h"

#define LIB                                                                                        \
  "typedef unsigned long size_t;\n"                                                                \
  "void* memcpy(void*, const void*, size_t); void* memset(void*, int, size_t);\n"                  \
  "int memcmp(const void*, const void*, size_t); size_t strlen(const char*);\n"                    \
  "char* strcpy(char*, const char*); char* strncpy(char*, const char*, size_t);\n"                 \
  "void* malloc(size_t); void free(void*);\n"
#define NUL "FORWARD_NULL|NULL_RETURNS|DEREF_AFTER_NULL"
#define PROP                                                                                       \
  "struct V { int n; }; const struct V* get_prop(void*, int); void use(int);\n"                    \
  "void tested(void* p){ const struct V* v;\n"                                                     \
  "  v = get_prop(p, 1); if (v) use(v->n);\n"                                                      \
  "  v = get_prop(p, 2); if (!v) return; use(v->n);\n"                                             \
  "  v = get_prop(p, 3); use(v ? v->n : 0);\n"                                                     \
  "  v = get_prop(p, 4); if (v != 0) use(v->n); }\n"
#define RARELY                                                                                     \
  "struct V { int n; }; const struct V* get_prop(void*, int); void use(int);\n"                    \
  "void tested(void* p){ const struct V* v;\n"                                                     \
  "  v = get_prop(p, 1); if (v) use(v->n);\n"                                                      \
  "  v = get_prop(p, 2); use(v->n);\n"                                                             \
  "  v = get_prop(p, 3); use(v->n); }\n"
#define OPS                                                                                        \
  "struct C; struct O { int (*open)(struct C*); void (*close)(struct C*); };\n"                    \
  "struct C { struct O* ops; int n; }; void log_it(void);\n"                                       \
  "void shut(struct C* c){ if (c->ops->close) c->ops->close(c); }\n"
#define POOL                                                                                       \
  "typedef unsigned long size_t;\n"                                                                \
  "void* gf_malloc(size_t); void* gf_realloc(void*, size_t); char* gf_strdup(const char*);\n"      \
  "void gf_free(void*); int seek(int); void add(void*); void* memset(void*, int, size_t);\n"       \
  "struct font { int n; int m; };\n"

KAGAMI_REVIEW_CASES(
    T111,
    // --- a null pointer given to a function that reads or writes through it ---
    Case{"memcpy_of_literal_null", "c", NUL, true,
         LIB "void f(char* d){ const char* s = 0; memcpy(d, s, 16); }"},
    Case{"memcpy_after_a_test", "c", NUL, true,
         LIB "void f(char* d, const char* s){ if (!s) d[0] = 1; memcpy(d, s, 16); }"},
    Case{"memcpy_tested_and_left", "c", NUL, false,
         LIB "void f(char* d, const char* s){ if (!s) return; memcpy(d, s, 16); }"},
    Case{"memcpy_through_a_parameter", "c", NUL, true,
         LIB "static void copy(void* d, const void* s){ memcpy(d, s, 16); }\n"
             "void f(char* out){ copy(out, 0); }"},
    Case{"strlen_of_null", "c", NUL, true, LIB "size_t f(void){ char* s = 0; return strlen(s); }"},
    Case{"strcpy_to_null_branch", "c", NUL, true,
         LIB "void f(char* d, const char* s){ if (d == 0) strcpy(d, s); }"},
    Case{"memset_null_of_a_size", "c", NUL, true,
         LIB "struct S { int a[4]; }; void f(struct S* p){ if (!p) memset(p, 0, sizeof(*p)); }"},
    // Nothing is touched where the count is, or may be, 0.
    Case{"memcpy_of_nothing", "c", NUL, false, LIB "void f(char* d){ memcpy(d, 0, 0); }"},
    Case{"memcpy_with_unknown_count", "c", NUL, false,
         LIB "void f(char* d, const char* s, size_t n){ if (!s) d[0] = 1; memcpy(d, s, n); }"},
    Case{"empty_copy_of_nothing", "c", NUL, false,
         LIB "void f(char* d, int c){ const char* s = 0; size_t n = 0;\n"
             "  if (c) { s = \"ab\"; n = 2; } memcpy(d, s, n); }"},
    Case{"strncpy_of_none", "c", NUL, false, LIB "void f(char* d){ strncpy(d, 0, 0); }"},
    // --- what most calls of the unit test ---
    Case{"result_usually_tested", "c", NUL, true,
         PROP "void f(void* p){ const struct V* v = get_prop(p, 9); use(v->n); }"},
    // Set on either of two ways, tested once after both.
    Case{"result_tested_after_a_branch", "c", NUL, true,
         "struct V { int n; }; const struct V* get_prop(void*, int); void use(int);\n"
         "const struct V* other(void*);\n"
         "void tested(void* p, int c){ const struct V* v;\n"
         "  if (c) v = get_prop(p, 1); else v = other(p); if (v) use(v->n);\n"
         "  if (c) v = get_prop(p, 2); else v = other(p); if (v) use(v->n); }\n"
         "void f(void* p){ const struct V* v = get_prop(p, 9); use(v->n); }"},
    Case{"result_tested_here_too", "c", NUL, false,
         PROP "void f(void* p){ const struct V* v = get_prop(p, 9); if (v) use(v->n); }"},
    Case{"result_rarely_tested", "c", NUL, false,
         RARELY "void f(void* p){ const struct V* v = get_prop(p, 9); use(v->n); }"},
    // --- a callback that other code tests ---
    Case{"callback_without_the_test", "c", NUL, true,
         OPS "void f(struct C* c){ log_it(); c->ops->close(c); }"},
    Case{"callback_tested_here", "c", NUL, false,
         OPS "void f(struct C* c){ if (c->ops->close) { log_it(); c->ops->close(c); } }"},
    Case{"callback_nobody_tests", "c", NUL, false,
         OPS "void f(struct C* c){ log_it(); c->ops->open(c); }"},
    Case{"callback_only_asked_about", "c", NUL, false,
         "struct C; struct O { void (*close)(struct C*); }; struct C { struct O* ops; };\n"
         "int closes(struct C* c){ return c->ops->close != 0; }\n"
         "void f(struct C* c){ c->ops->close(c); }"},
    // --- allocators known from their declaration ---
    Case{"program_allocator_leaks", "c", "LEAK", true,
         POOL "int f(void){ struct font* ft = gf_malloc(sizeof(*ft)); if (!ft) return -1;\n"
              "  if (seek(1)) return -2; add(ft); return 0; }"},
    Case{"program_allocator_released", "c", "LEAK", false,
         POOL "int f(void){ struct font* ft = gf_malloc(sizeof(*ft)); if (!ft) return -1;\n"
              "  if (seek(1)) { gf_free(ft); return -2; } add(ft); return 0; }"},
    // Its own test of the result is an ordinary test.
    Case{"program_allocator_tested", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK|DEAD_CODE",
         false, POOL "void f(void){ struct font* ft = gf_malloc(8); if (!ft) return; add(ft); }"},
    Case{"program_block_freed_twice", "c", "DOUBLE_FREE", true,
         POOL "void f(char* s){ char* p = gf_strdup(s); gf_free(p); gf_free(p); }"},
    // --- an allocation left with the caller, never tested ---
    Case{"stored_in_member_then_success", "c", NUL, true,
         LIB "struct S { char* buf; }; int f(struct S* s, int n){ if (n < 0) return -1;\n"
             "  s->buf = malloc(n); return 0; }"},
    Case{"stored_and_tested", "c", NUL, false,
         LIB "struct S { char* buf; }; int f(struct S* s, int n){ if (n < 0) return -1;\n"
             "  s->buf = malloc(n); if (!s->buf) return -1; return 0; }"},
    Case{"stored_in_output_parameter", "c", NUL, true,
         LIB "int f(char** out, int n){ if (n < 0) return -1; *out = malloc(n); return 0; }"},
    Case{"stored_then_a_count_returned", "c", NUL, true,
         LIB "struct S { char* buf; }; int f(struct S* s, int n){ if (n < 0) return -1;\n"
             "  s->buf = malloc(64); return n; }"},
    Case{"stored_then_error_returned", "c", NUL, false,
         LIB "struct S { char* buf; }; int f(struct S* s, int n){ s->buf = malloc(64);\n"
             "  if (n < 0) { free(s->buf); return -1; } if (!s->buf) return -2; return n; }"},
    // Nothing to report failure with: the caller has to look.
    Case{"stored_by_a_function_that_cannot_fail", "c", NUL, false,
         LIB "struct S { char* buf; }; void f(struct S* s, int n){ s->buf = malloc(n); }"},
    Case{"stored_and_passed_to_a_test", "c", NUL, false,
         LIB "struct S { char* buf; }; int check(void*); int f(struct S* s, int n){\n"
             "  s->buf = malloc(n); if (check(s->buf)) return -1; return 0; }"});
