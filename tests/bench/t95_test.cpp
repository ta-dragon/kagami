// T-95: what a project's own functions do, inferred from their bodies or
// named by a configuration. Each silent case is the twin of a reported one.
#include "review/support.h"

#include "backend/parallel.h"
#include "engine/external_models.h"

#define DECLS                                                                                      \
  "extern void* malloc(unsigned long); extern void free(void*); extern void abort(void);\n"        \
  "extern void exit(int); extern void touch(void); extern char* strdup(const char*);\n"
#define XMALLOC                                                                                    \
  "static void die(void){ exit(1); }\n"                                                            \
  "static void* xmalloc(unsigned long n){ void* p = malloc(n); if (!p) die(); return p; }\n"
#define CHAIN                                                                                      \
  "static void* a1(unsigned long n){ return xmalloc(n); }\n"                                       \
  "static void* a2(unsigned long n){ return a1(n); }\n"                                            \
  "static void* a3(unsigned long n){ return a2(n); }\n"                                            \
  "static void* a4(unsigned long n){ return a3(n); }\n"                                            \
  "static void* a5(unsigned long n){ return a4(n); }\n"
#define S                                                                                          \
  "struct S { char* name; int v; };\n"                                                             \
  "static void S_free(struct S* s){ if (!s) return; free(s->name); free(s); }\n"
#define O "struct O { int ref; int v; };\n"
#define TABLE                                                                                      \
  "struct T { int v; }; static struct T table[4];\n"                                               \
  "static struct T* find(int k){ if (k < 0 || k >= 4) return 0; return &table[k]; }\n"
#define ASKS(n) "int " n "(int k){ struct T* t = find(k); if (!t) return 0; return t->v; }\n"

#define NUL "NULL_RETURNS|FORWARD_NULL"
#define HEAP "USE_AFTER_FREE|DOUBLE_FREE"
#define EVERY "LEAK|USE_AFTER_FREE|DOUBLE_FREE|NULL_RETURNS|FORWARD_NULL"

KAGAMI_REVIEW_CASES(
    T95,
    // --- allocation and release wrappers, read off their bodies ---
    Case{"wrapper_leak", "c", "LEAK", true,
         DECLS XMALLOC
         "int f(int c){ char* p = xmalloc(4); if (c) return -1; free(p); return 0; }"},
    Case{"wrapper_never_null", "c", NUL, false,
         DECLS XMALLOC "void f(void){ char* p = xmalloc(4); p[0] = 1; free(p); }"},
    Case{"wrapper_of_wrappers_leak", "c", "LEAK", true,
         DECLS XMALLOC CHAIN
         "int f(int c){ char* p = a5(4); if (c) return -1; free(p); return 0; }"},
    Case{"wrapper_of_wrappers_never_null", "c", NUL, false,
         DECLS XMALLOC CHAIN "void f(void){ char* p = a5(4); p[0] = 1; free(p); }"},
    Case{"destroy_frees_members_and_object", "c", HEAP, true,
         DECLS S "int f(struct S* s){ S_free(s); return s->v; }"},
    Case{"destroy_once", "c", HEAP, false,
         DECLS S "void f(struct S* s){ if (s) touch(); S_free(s); }"},
    Case{"constructor_leak", "c", "LEAK", true,
         DECLS S
         "static struct S* S_new(void){ struct S* s = malloc(sizeof *s); if (!s) return 0;\n"
         "  s->name = strdup(\"a\"); if (!s->name) { free(s); return 0; } return s; }\n"
         "int f(int c){ struct S* s = S_new(); if (!s) return 0; if (c) return 1;\n"
         "  S_free(s); return 0; }"},
    // --- functions that do not return, or only when a condition holds ---
    Case{"never_returns_through_if", "c", NUL, false,
         DECLS "static void die(void){ if (0); else abort(); }\n"
               "void f(void){ int* p = malloc(4); if (!p) die(); *p = 1; free(p); }"},
    Case{"returns_only_when_true", "c", NUL, false,
         DECLS "static void assume(int c){ if (!c) abort(); }\n"
               "void f(void){ int* p = malloc(4); assume(p != 0); *p = 1; free(p); }"},
    Case{"returns_only_when_set", "c", NUL, false,
         DECLS "static void check(const void* p){ if (!p) abort(); }\n"
               "void f(void){ int* p = malloc(4); check(p); *p = 1; free(p); }"},
    Case{"returns_either_way", "c", NUL, true,
         DECLS "static void warn(const void* p){ if (!p) touch(); }\n"
               "void f(void){ int* p = malloc(4); warn(p); *p = 1; free(p); }"},
    // --- reference counting ---
    Case{"unref_twice", "c", HEAP, false,
         DECLS O "static void unref(struct O* o){ if (--o->ref == 0) free(o); }\n"
                 "void f(struct O* o){ unref(o); unref(o); }"},
    Case{"use_after_unref", "c", HEAP, false,
         DECLS O "static void unref(struct O* o){ o->ref -= 1; if (o->ref > 0) return; free(o); }\n"
                 "int f(struct O* o){ unref(o); return o->v; }"},
    Case{"atomic_unref_twice", "c", HEAP, false,
         DECLS O "static void put(struct O* o){\n"
                 "  if (__sync_sub_and_fetch(&o->ref, 1) == 0) free(o); }\n"
                 "void f(struct O* o){ put(o); put(o); }"},
    Case{"builtin_atomic_unref_twice", "c", HEAP, false,
         DECLS O "static void put(struct O* o){\n"
                 "  if (__atomic_sub_fetch(&o->ref, 1, 5) == 0) free(o); }\n"
                 "void f(struct O* o){ put(o); put(o); }"},
    Case{"counter_class_twice", "cpp", HEAP, false,
         "struct A { int n; int operator--(); };\n"
         "struct O { A refs; void drop(){ if (--refs == 0) delete this; } };\n"
         "void f(O* o){ o->drop(); o->drop(); }"},
    Case{"release_method_twice", "cpp", HEAP, false,
         "struct O { int ref; void release(){ if (--ref == 0) delete this; } };\n"
         "void f(O* o){ o->release(); o->release(); }"},
    Case{"ref_then_unref_twice", "c", EVERY, false,
         DECLS O "static void ref(struct O* o){ o->ref++; }\n"
                 "static void unref(struct O* o){ if (--o->ref == 0) free(o); }\n"
                 "void f(void){ struct O* o = malloc(sizeof *o); if (!o) return; o->ref = 1;\n"
                 "  ref(o); unref(o); o->v = 1; unref(o); }"},
    Case{"counted_list_still_frees", "c", HEAP, true,
         DECLS "struct L { int count; }; struct N { int v; };\n"
               "static void drop(struct L* l, struct N* n){ l->count--; free(n); }\n"
               "int f(struct L* l, struct N* n){ drop(l, n); return n->v; }"},
    // --- null only as the answer to a question ---
    Case{"precondition_null", "c", NUL, false, DECLS TABLE "int f(int k){ return find(k)->v; }"},
    Case{"precondition_passed_on", "c", NUL, false,
         DECLS TABLE "static struct T* get(int k){ return find(k); }\n"
                     "int f(int k){ return get(k)->v; }"},
    Case{"precondition_most_callers_test", "c", NUL, true,
         DECLS TABLE ASKS("a") ASKS("b") "int f(int k){ return find(k)->v; }"},
    Case{"precondition_broken_by_constant", "c", NUL, true,
         DECLS TABLE "int f(void){ return find(7)->v; }"},
    Case{"precondition_macro", "c", NUL, false,
         "#define RETURN_UNLESS(c) do { if (!(c)) return 0; } while (0)\n"
         "struct T { int v; }; struct A { struct T t[4]; };\n"
         "static struct T* get(struct A* a){ RETURN_UNLESS(a); return &a->t[0]; }\n"
         "int f(struct A* a){ return get(a)->v; }"},
    Case{"failure_is_not_a_precondition", "c", NUL, true,
         DECLS "static int* make(int n){ int* p; if (n < 0) return 0; p = malloc(4);\n"
               "  if (!p) return 0; return p; }\n"
               "void f(int n){ int* p = make(n); *p = 1; free(p); }"},
    // --- libraries whose source is not in the project ---
    Case{"glib_leak", "c", "LEAK", true,
         "void* g_malloc(unsigned long); void g_free(void*);\n"
         "int f(int c){ char* p = g_malloc(4); if (c) return -1; g_free(p); return 0; }"},
    Case{"glib_double_free", "c", HEAP, true,
         "char* g_strdup(const char*); void g_free(void*);\n"
         "void f(void){ char* p = g_strdup(\"a\"); g_free(p); g_free(p); }"},
    Case{"glib_never_null", "c", NUL, false,
         "void* g_malloc(unsigned long); void g_free(void*);\n"
         "void f(void){ char* p = g_malloc(4); p[0] = 1; g_free(p); }"},
    Case{"libav_may_fail", "c", NUL, true,
         "void* av_malloc(unsigned long); void av_free(void*);\n"
         "void f(void){ char* p = av_malloc(4); p[0] = 1; av_free(p); }"},
    Case{"libav_freep_clears", "c", EVERY, false,
         "void* av_malloc(unsigned long); void av_freep(void*);\n"
         "void f(void){ char* p = av_malloc(4); av_freep(&p); av_freep(&p); }"},
    Case{"libav_use_after_freep", "c", NUL, true,
         "void* av_malloc(unsigned long); void av_freep(void*);\n"
         "int f(void){ char* p = av_malloc(4); av_freep(&p); return p[0]; }"},
    Case{"openssl_double_free", "c", HEAP, true,
         "typedef struct bignum BIGNUM; BIGNUM* BN_new(void); void BN_free(BIGNUM*);\n"
         "void f(void){ BIGNUM* b = BN_new(); BN_free(b); BN_free(b); }"},
    // A reference-counted object's release is left unknown.
    Case{"openssl_counted_release", "c", EVERY, false,
         "typedef struct x509 X509; X509* X509_new(void); void X509_free(X509*);\n"
         "void f(void){ X509* x = X509_new(); X509_free(x); X509_free(x); }"},
    Case{"x_free_then_use", "c", HEAP, true,
         "void XFree(void*); struct H { struct I { int pitch; }* image; };\n"
         "int f(struct H* h){ XFree(h->image); return h->image->pitch; }"},
    Case{"buffer_of_wrapper_size", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "void* g_malloc(unsigned long); void g_free(void*);\n"
         "void f(void){ char* p = g_malloc(4); p[6] = 1; g_free(p); }"},
    Case{"dictionary_takes_the_string", "c", "LEAK", false,
         "void* av_malloc(unsigned long); void av_dict_set(void*, const char*, const char*, int);\n"
         "int f(void* d){ char* p = av_malloc(4); if (!p) return -1;\n"
         "  av_dict_set(d, \"k\", p, 8); return 0; }"},
    // A function the project defines is read, whatever the table says of it.
    Case{"own_function_beats_table", "c", HEAP, false,
         "void g_free(void* p){ (void)p; }\n"
         "void f(int* p){ g_free(p); g_free(p); }"});

namespace {

size_t count(const backend::ParallelResult& result, const std::string& function,
             const std::string& checker) {
  size_t n = 0;
  for (const auto& r : result.results) {
    for (const auto& d : r.defects) {
      if (d.function == function && d.checker.name == checker)
        ++n;
    }
  }
  return n;
}

backend::ParallelResult analyzeProject(const TempDir& tmp, unsigned jobs,
                                       const analysis::DriverOptions& driver = {}) {
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  backend::ParallelOptions options;
  options.dir = tmp.root.generic_string();
  options.jobs = jobs;
  return backend::parallelAnalyzeDir(options, registry, driver);
}

/// The wrappers in one file, their users in another.
TEST(T95, AcrossFiles) {
  TempDir tmp;
  tmp.write("w.c", DECLS "struct S { char* name; int v; };\n"
                         "static void die(void){ exit(1); }\n"
                         "void* xmalloc(unsigned long n){ void* p = malloc(n); if (!p) die();\n"
                         "  return p; }\n"
                         "void assume(int c){ if (!c) abort(); }\n"
                         "void S_free(struct S* s){ free(s->name); free(s); }\n");
  tmp.write("m.c", "struct S { char* name; int v; };\n"
                   "void* malloc(unsigned long); void free(void*);\n"
                   "void* xmalloc(unsigned long); void assume(int); void S_free(struct S*);\n"
                   "int leak(int c){ char* p = xmalloc(4); if (c) return -1; free(p); return 0; }\n"
                   "void fine(void){ int* p = malloc(4); assume(p != 0); *p = 1; free(p); }\n"
                   "int gone(struct S* s){ S_free(s); return s->v; }\n");
  for (const unsigned jobs : {1u, 4u}) {
    const auto result = analyzeProject(tmp, jobs);
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_EQ(count(result, "leak", "LEAK"), 1u) << jobs;
    EXPECT_EQ(count(result, "fine", "NULL_RETURNS"), 0u) << jobs;
    EXPECT_GE(count(result, "gone", "USE_AFTER_FREE"), 1u) << jobs;
  }
}

const char* const kOwn =
    "void* pool_get(unsigned long); void pool_put(int, void*); void stop(void);\n"
    "void* pool_find(int); void drop(void**);\n"
    "int leak(int c){ char* p = pool_get(4); if (c) return -1; pool_put(0, p); return 0; }\n"
    "void twice(void){ char* p = pool_get(4); pool_put(0, p); pool_put(0, p); }\n"
    "void ends(void){ int* p = 0; stop(); *p = 1; }\n"
    "void unchecked(void){ char* p = pool_get(4); p[0] = 1; pool_put(0, p); }\n"
    "void cleared(void){ void* p = pool_get(4); drop(&p); drop(&p); }\n";

TEST(T95, ConfigurationNamesWhatHasNoBody) {
  TempDir tmp;
  tmp.write("a.c", kOwn);
  const auto unknown = analyzeProject(tmp, 1);
  EXPECT_EQ(count(unknown, "leak", "LEAK"), 0u);
  EXPECT_EQ(count(unknown, "ends", "FORWARD_NULL"), 1u);

  engine::UserModels models;
  ASSERT_EQ(engine::parseModels("# pool\n"
                                "alloc    pool_get  malloc nonnull size=1\n"
                                "free     pool_put  arg=2\n"
                                "noreturn stop\n"
                                "freep    drop\n",
                                models),
            "");
  analysis::DriverOptions driver;
  driver.models = &models;
  const auto told = analyzeProject(tmp, 1, driver);
  EXPECT_EQ(count(told, "leak", "LEAK"), 1u);
  EXPECT_EQ(count(told, "twice", "DOUBLE_FREE"), 1u);
  EXPECT_EQ(count(told, "ends", "FORWARD_NULL"), 0u);
  EXPECT_EQ(count(told, "unchecked", "NULL_RETURNS"), 0u);
  EXPECT_EQ(count(told, "cleared", "DOUBLE_FREE"), 0u);
}

TEST(T95, ConfigurationMistakesAreNamed) {
  engine::UserModels models;
  EXPECT_EQ(engine::parseModels("alloc a\nbogus b\n", models), "line 2: unknown kind 'bogus'");
  EXPECT_EQ(engine::parseModels("alloc\n", models), "line 1: a name is missing");
  EXPECT_EQ(engine::parseModels("free f arg=0\n", models), "line 1: unknown word 'arg=0'");
  EXPECT_EQ(engine::parseModels("\r\n  # only a comment\r\nkeep k # trailing\r\n", models), "");
  EXPECT_EQ(models.functions.count("k"), 1u);
}

} // namespace
