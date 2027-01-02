// T-104: releases known from a declaration, library results that may be null,
// and walks that leave a list. Each silent case is the twin of a reported one.
#include "review/support.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long); extern void free(void*); extern void touch(int);\n"
#define GF                                                                                         \
  DECLS "void gf_free(void* ptr); void* gf_malloc(unsigned long);\nstruct N { int type; int v; "   \
        "};\n"
#define TIME                                                                                       \
  "typedef long time_t; struct tm { int tm_year; };\n"                                             \
  "struct tm* localtime(const time_t*); struct tm* gmtime(const time_t*);\n"                       \
  "unsigned long strftime(char*, unsigned long, const char*, const struct tm*);\n"
#define ENV "char* getenv(const char*);\n"
#define NODE "struct C { int tt; struct C* super; struct C* next; int key; };\n"

#define HEAP "USE_AFTER_FREE|DOUBLE_FREE"
#define NUL "NULL_RETURNS|FORWARD_NULL"
#define ANY "USE_AFTER_FREE|DOUBLE_FREE|INVALID_FREE|DELETE_MISMATCH"

KAGAMI_REVIEW_CASES(
    T104,
    // --- a release known from its declaration ---
    Case{"declared_free_then_read", "c", HEAP, true,
         GF "int f(struct N* a){ int n = 0;\n"
            "  switch (a->type) { case 1: n = 1; break; default: gf_free(a); break; }\n"
            "  if (a->type != 2) n += a->v;\n"
            "  return n; }"},
    Case{"declared_free_then_leave", "c", HEAP, false,
         GF "int f(struct N* a){ int n = 0;\n"
            "  switch (a->type) { case 1: n = 1; break; default: gf_free(a); return 0; }\n"
            "  if (a->type != 2) n += a->v;\n"
            "  return n; }"},
    Case{"declared_free_twice", "c", HEAP, true,
         GF "void f(char* p, int c){ if (c) gf_free(p); gf_free(p); }"},
    Case{"declared_free_pointer_reassigned", "c", HEAP, false,
         GF "void f(char* p){ gf_free(p); p = malloc(4); gf_free(p); }"},
    Case{"declared_free_pointer_cleared", "c", HEAP, false,
         GF "void f(char* p, int c){ if (c) { gf_free(p); p = 0; } gf_free(p); }"},
    Case{"camel_case_free", "c", HEAP, true,
         "void* MemAlloc(int); void MemFree(void*); int f(int* p){ MemFree(p); return *p; }"},
    Case{"short_prefix_free", "c", HEAP, true,
         "void* zmalloc(int); void zfree(void*); int f(int* p){ zfree(p); return *p; }"},
    Case{"tracking_free", "c", HEAP, true,
         "void* mem_alloc(int); void mem_free(void* p, const char* file, int line);\n"
         "int f(int* p){ mem_free(p, __FILE__, __LINE__); return *p; }"},
    // A typed release may free only what the object holds.
    Case{"typed_free", "c", HEAP, false,
         "struct L { int n; }; void* list_alloc(int); void list_free(struct L* l);\n"
         "int f(struct L* l){ list_free(l); list_free(l); return l->n; }"},
    // A `T**` is often released through: what it points at goes, not it.
    Case{"free_and_clear_convention", "c", HEAP, false,
         "void mem_free(void*); void* mem_malloc(unsigned long);\n"
         "void f(char** pd, char* e){ mem_free(pd); *pd = e; }"},
    // No allocator goes with it: it may free what the object holds.
    Case{"free_without_an_allocator", "c", HEAP, false,
         "void x_opt_free(void*); void* x_malloc(int);\n"
         "int f(int* p){ x_opt_free(p); x_opt_free(p); return *p; }"},
    // One reference is dropped, not the object.
    Case{"declared_unref", "c", HEAP, false,
         "void obj_unref(void*); int f(int* p){ obj_unref(p); obj_unref(p); return *p; }"},
    Case{"not_the_word_free", "c", HEAP, false,
         "void lock_nofree(void*); void set_carefree(void*); void* lock_alloc(int);\n"
         "int f(int* p){ lock_nofree(p); set_carefree(p); return *p; }"},
    Case{"pool_release_of_another_argument", "c", HEAP, false,
         "struct P { int n; }; void* pool_alloc(int); void pool_free(struct P*, void*);\n"
         "int f(struct P* pool, int* a){ pool_free(pool, a); return pool->n; }"},
    Case{"free_with_a_result", "c", HEAP, false,
         "void* try_alloc(int); int try_free(void*); int f(int* p){ if (!try_free(p)) return *p; "
         "return 0; }"},
    Case{"declared_free_of_a_local", "c", ANY, false,
         "void lock_free(void*); void* lock_alloc(int); struct S { int a[4]; int m; };\n"
         "int f(struct S* s){ struct S local; char buf[8]; local.m = 1;\n"
         "  lock_free(&local); lock_free(buf); lock_free(&s->m); lock_free(&s->m);\n"
         "  return local.m + s->m; }"},
    Case{"declared_free_of_new", "cpp", ANY, false,
         "extern \"C\" void* my_malloc(int); extern \"C\" void my_free(void*); struct O { int v; "
         "};\n"
         "void f(){ O* o = new O(); my_free(o); }"},
    // A body in the file is followed instead of the name.
    Case{"body_that_only_clears", "c", HEAP, false,
         "struct B { int v; }; void* b_alloc(int); static void b_free(void* p){ ((struct B*)p)->v "
         "= 0; }\n"
         "int f(struct B* b){ b_free(b); b_free(b); return b->v; }"},
    // --- library functions that may return null ---
    Case{"localtime_into_strftime", "c", NUL, true,
         TIME "void f(time_t t, char* b){ struct tm* tm = localtime(&t);\n"
              "  strftime(b, 64, \"%Y\", tm); }"},
    Case{"localtime_tested", "c", NUL, false,
         TIME "void f(time_t t, char* b){ struct tm* tm = localtime(&t);\n"
              "  if (tm) strftime(b, 64, \"%Y\", tm); }"},
    Case{"gmtime_read", "c", NUL, true, TIME "int f(time_t t){ return gmtime(&t)->tm_year; }"},
    Case{"getenv_into_strtol", "c", NUL, true,
         ENV "long strtol(const char*, char**, int);\n"
             "long f(void){ return strtol(getenv(\"PORT\"), 0, 10); }"},
    Case{"getenv_tested_into_strtol", "c", NUL, false,
         ENV "long strtol(const char*, char**, int);\n"
             "long f(void){ const char* s = getenv(\"PORT\"); return s ? strtol(s, 0, 10) : 0; }"},
    Case{"getenv_into_strcasecmp", "c", NUL, true,
         ENV "int strcasecmp(const char*, const char*);\n"
             "int f(void){ return strcasecmp(getenv(\"TERM\"), \"dumb\"); }"},
    Case{"getpwnam_read", "c", NUL, true,
         "struct passwd { int pw_uid; }; struct passwd* getpwnam(const char*);\n"
         "int f(const char* n){ struct passwd* p = getpwnam(n); return p->pw_uid; }"},
    Case{"getpwnam_tested", "c", NUL, false,
         "struct passwd { int pw_uid; }; struct passwd* getpwnam(const char*);\n"
         "int f(const char* n){ struct passwd* p = getpwnam(n); return p ? p->pw_uid : -1; }"},
    Case{"own_function_of_that_name", "c", NUL, false,
         "struct E { int v; }; static struct E e; static struct E* tfind(void){ return &e; }\n"
         "int f(void){ return tfind()->v; }"},
    Case{"strftime_without_room", "c", NUL, false,
         TIME "void f(const struct tm* tm){ strftime(0, 0, \"%Y\", tm); }"},
    // --- a walk that leaves a list ---
    Case{"walk_past_the_end", "c", "FORWARD_NULL", true,
         NODE "struct C* real(struct C* c){ if (c == 0) return 0;\n"
              "  while (c->tt == 1 || c->tt == 2) { c = c->super; }\n"
              "  return c; }"},
    Case{"walk_with_a_test", "c", "FORWARD_NULL", false,
         NODE "struct C* real(struct C* c){ if (c == 0) return 0;\n"
              "  while (c->tt == 1 || c->tt == 2) { c = c->super; if (!c) return 0; }\n"
              "  return c; }"},
    Case{"walk_in_a_for", "c", "FORWARD_NULL", true,
         NODE "void touch(int); int f(struct C* c){ if (!c) return 0;\n"
              "  for (; c->tt != 3; c = c->next) touch(c->key);\n"
              "  return c->key; }"},
    Case{"condition_tests_the_pointer", "c", "FORWARD_NULL", false,
         NODE "struct C* f(struct C* c){ if (!c) return 0;\n"
              "  while (c && c->tt == 1) c = c->super;\n"
              "  return c; }"},
    Case{"condition_tests_the_link", "c", "FORWARD_NULL", false,
         NODE "struct C* last(struct C* c){ if (!c) return 0;\n"
              "  while (c->next) c = c->next;\n"
              "  return c; }"},
    Case{"circular_list", "c", "FORWARD_NULL", false,
         NODE "int f(struct C* head){ struct C* c; int n = 0; if (!head) return 0;\n"
              "  c = head; while (c->next != head) { c = c->next; ++n; } return n; }"},
    Case{"sentinel", "c", "FORWARD_NULL", false,
         NODE "extern struct C nil;\n"
              "int f(struct C* c){ if (!c) return 0;\n"
              "  while (c != &nil && c->tt == 1) c = c->next; return c->key; }"},
    Case{"head_never_tested", "c", "FORWARD_NULL", false,
         NODE "struct C* f(struct C* c){ while (c->tt == 1) c = c->super; return c; }"},
    Case{"tested_then_reassigned", "c", "FORWARD_NULL", false,
         NODE "struct C* other(void);\n"
              "struct C* f(struct C* c){ if (!c) return 0; c = other();\n"
              "  while (c->tt == 1) c = c->super; return c; }"},
    Case{"body_leaves_on_the_link", "c", "FORWARD_NULL", false,
         NODE "struct C* f(struct C* c){ if (!c) return 0;\n"
              "  while (c->tt == 1) { if (!c->super) break; c = c->super; }\n"
              "  return c; }"});
