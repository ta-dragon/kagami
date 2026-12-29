// tests/review/r09_test.cpp — docs/review/0001 R09: functions that may return
// NULL, and claims that an unparsed statement could refute.
#include "review/support.h"

namespace {

#define ALLOC                                                                                      \
  "typedef unsigned long long size_t;\n"                                                           \
  "extern void* malloc(size_t); extern void* calloc(size_t,size_t);\n"                             \
  "extern void* realloc(void*,size_t); extern void free(void*);\n"
#define NUL "NULL_RETURNS|FORWARD_NULL"
#define RET "NULL_RETURNS"
#define DEAD "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK"
#define PAIR(name, decl, type, call, use)                                                          \
  Case{name "_unchecked", "c", RET, true,                                                          \
       decl "\nvoid f(const char*s,int n){ " type " p=" call "; " use "; }"},                      \
      Case{name "_checked", "c", RET "|" DEAD, false,                                              \
           decl "\nvoid f(const char*s,int n){ " type " p=" call "; if(!p) return; " use "; }"}

KAGAMI_REVIEW_CASES(
    R09,
    Case{"checked_parameter", "c", RET, false, "int f(char *p){ if(!p) return 0; return *p; }"},
    Case{"malloc_check_is_useful", "c", DEAD "|" RET, false,
         ALLOC "int f(void){ int *p=malloc(4); if(!p) return 1; *p=1; free(p); return 0; }"},
    Case{"unchecked_malloc", "c", NUL, true,
         ALLOC "void f(void){ int *p=malloc(4); *p=1; free(p); }"},
    Case{"static_callee_returns_null", "c", NUL, true,
         "static int* g(int c){ static int v; if(c) return 0; return &v; }\n"
         "int f(int c){ int *p=g(c); return *p; }"},

    PAIR("calloc", ALLOC, "int*", "calloc(n,4)", "*p=1; free(p)"),
    PAIR("realloc", ALLOC, "int*", "realloc(0,n)", "*p=1; free(p)"),
    PAIR("fopen",
         "typedef struct F{int x;} FILE; FILE* fopen(const char*,const char*);"
         " int fclose(FILE*); int fgetc(FILE*);",
         "FILE*", "fopen(s,\"r\")", "fgetc(p); fclose(p)"),
    PAIR("getenv", "char* getenv(const char*); int g;", "char*", "getenv(s)", "g=*p"),
    PAIR("strchr", "char* strchr(const char*,int); int g;", "char*", "strchr(s,n)", "g=p[1]"),
    PAIR("strrchr", "char* strrchr(const char*,int);", "char*", "strrchr(s,n)", "*p=0"),
    PAIR("strstr", "char* strstr(const char*,const char*);", "char*", "strstr(s,\"a\")", "*p=0"),
    PAIR("memchr", "void* memchr(const void*,int,unsigned long);", "char*", "memchr(s,0,n)",
         "*p=0"),
    PAIR("strtok", "char* strtok(char*,const char*);", "char*", "strtok(0,s)", "*p=0"),
    PAIR("bsearch",
         "void* bsearch(const void*,const void*,unsigned long,unsigned long,"
         "int(*)(const void*,const void*));",
         "const char*", "bsearch(s,s,n,1,0)", "n=*p"),
    PAIR("localtime",
         "struct tm{int y;}; typedef long time_t; struct tm* localtime(const time_t*);",
         "struct tm*", "localtime(0)", "n=p->y"),
    PAIR("fgets",
         "typedef struct F FILE; char* fgets(char*,int,FILE*); extern FILE* in; char b[8];",
         "char*", "fgets(b,8,in)", "n=*p"),
    PAIR("strdup", "char* strdup(const char*); void free(void*);", "char*", "strdup(s)",
         "*p=0; free(p)"),

    Case{"deref_by_library_call", "c", RET, true,
         "char* getenv(const char*); unsigned long strlen(const char*);\n"
         "unsigned long f(void){ return strlen(getenv(\"A\")); }"},
    Case{"direct_deref", "c", RET, true,
         "char* getenv(const char*); int f(void){ return *getenv(\"A\"); }"},
    Case{"unknown_function", "c", NUL, false,
         "extern int* make(void); int f(void){ return *make(); }"},
    Case{"extern_after_check", "c", RET, false,
         "extern int* make(void); int f(void){ int *p=make(); if(!p){} return *p; }"},
    Case{"callee_never_null", "c", NUL, false,
         "static int v; static int* g(void){ return &v; }\nint f(void){ return *g(); }"},
    Case{"callee_returns_null_defined_later", "c", RET, true,
         "static int* g(int c);\nint f(int c){ return *g(c); }\n"
         "static int v; static int* g(int c){ return c ? &v : 0; }"},
    Case{"callee_passes_malloc_on", "c", RET, true,
         ALLOC
         "static int* g(void){ return malloc(4); }\nvoid f(void){ int *p=g(); *p=1; free(p); }"},
    Case{"callee_checks_malloc", "c", NUL, false,
         ALLOC "extern void exit(int);\n"
               "static int* g(void){ int*p=malloc(4); if(!p) exit(1); return p; }\n"
               "void f(void){ int *p=g(); *p=1; free(p); }"},
    Case{"recursive_callee", "c", RET, true,
         "static int v; static int* g(int n){ if(n>3) return g(n-1); if(n) return &v; return 0; }\n"
         "int f(int n){ return *g(n); }"},
    Case{"mutually_recursive_never_null", "c", NUL, false,
         "static int v; static int* h(int n);\n"
         "static int* g(int n){ return n ? h(n-1) : &v; }\n"
         "static int* h(int n){ return g(n); }\nint f(int n){ return *g(n); }"},
    Case{"copy_of_result", "c", RET, true,
         ALLOC "void f(void){ int *p=malloc(4); int *q=p; *q=1; free(p); }"},
    Case{"reassigned_result", "c", NUL, false,
         ALLOC "void f(void){ static int v; int *p=malloc(4); free(p); p=&v; *p=1; }"},
    Case{"checked_in_conditional", "c", RET, false,
         ALLOC "int f(void){ int *p=calloc(1,4); int v = p ? *p : 0; free(p); return v; }"},
    Case{"checked_in_conjunction", "c", RET, false,
         ALLOC "int f(void){ int *p=calloc(1,4); int v = p && *p; free(p); return v; }"},
    Case{"checked_by_assert", "c", RET, false,
         ALLOC "extern void __assert_fail(void);\n"
               "#define assert(x) ((x) ? (void)0 : __assert_fail())\n"
               "void f(void){ int *p=malloc(4); assert(p); *p=1; free(p); }"},
    Case{"early_return_on_null", "c", RET, false,
         ALLOC "void f(void){ int *p=malloc(4); if(p==0) return; *p=1; free(p); }"},
    Case{"goto_cleanup", "c", RET, false,
         ALLOC "int f(void){ int rc=1; int *p=malloc(4); if(!p) goto out; *p=1; rc=0;\n"
               "out: free(p); return rc; }"},
    Case{"goto_cleanup_wrong_label", "c", NUL, true,
         ALLOC "int f(void){ int *p=malloc(4); if(!p) goto out; *p=1;\n"
               "out: *p=0; free(p); return 0; }"},
    Case{"loop_search", "c", RET, false,
         "char* strchr(const char*,int);\n"
         "int f(const char*s){ int n=0; const char*p; for(p=strchr(s,'/'); p; p=strchr(p+1,'/'))\n"
         "n+=*p; return n; }"},
    Case{"throwing_new", "cpp", RET, false, "void f(){ int *p=new int; *p=1; delete p; }"},
    Case{"nothrow_new", "cpp", RET, true,
         "namespace std{ struct nothrow_t{}; extern const nothrow_t nothrow; }\n"
         "void* operator new(decltype(sizeof 0), const std::nothrow_t&) noexcept;\n"
         "void f(){ int *p=new(std::nothrow) int; *p=1; delete p; }"},
    Case{"reference_binds_result", "cpp", RET, true,
         "extern \"C\" void* malloc(decltype(sizeof 0));\n"
         "void f(){ int *p=static_cast<int*>(malloc(4)); int &r=*p; r=1; }"},
    Case{"method_returns_null", "cpp", RET, true,
         "struct S{ int v; int* find(int k){ return k==v ? &v : nullptr; }\n"
         "int get(int k){ return *find(k); } };"},

    // NULL_ASSIGN_THEN_CHECK / DEAD_ERROR_CHECK need every statement.
    Case{"complete_unit_dead_check", "c", DEAD, true,
         "int f(void){ int e=0; if(e) return 1; return 0; }"},
    Case{"incomplete_unit_no_always_claim", "c", DEAD, false,
         "#include \"no_such_header.h\"\n"
         "int f(void){ int e=0; FAILING(e); if(e) return 1; return 0; }"},
    Case{"incomplete_unit_no_null_claim", "c", NUL "|" DEAD, false,
         "#include \"no_such_header.h\"\n"
         "int f(int *q){ int *p=q; if(!p) return NOT_DECLARED; return *p; }"},
    Case{"incomplete_unit_no_null_arith", "c", "NULL_ARITH|DEREF_AFTER_NULL", false,
         "#include \"no_such_header.h\"\n"
         "char* f(char *p){ if(!p) return NOT_DECLARED; return p+1; }"},
    Case{"complete_unit_null_claim", "c", NUL, true, "int f(void){ int *p=0; return *p; }"});

} // namespace
