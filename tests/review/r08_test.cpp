// tests/review/r08_test.cpp — docs/review/0001 R08: handing memory or a
// stream to someone else is not a leak. Every kind of transfer has a pair:
// transferred, and a path on which it is not.
#include "review/support.h"

namespace {

#define ALLOC "extern void* malloc(unsigned long long); extern void free(void*);\n"
#define STDIO                                                                                      \
  "typedef struct F FILE; extern FILE* fopen(const char*,const char*);\n"                          \
  "extern int fclose(FILE*); extern int fputs(const char*,FILE*);\n"
#define MEM "LEAK"
#define RES "RESOURCE_LEAK"

KAGAMI_REVIEW_CASES(
    R08, Case{"returned", "c", MEM, false, ALLOC "void* f(void){ void *p=malloc(4); return p; }"},
    Case{"returned_some_paths", "c", MEM, true,
         ALLOC "void* f(int c){ void *p=malloc(4); if(c) return 0; return p; }"},
    Case{"out_param", "c", MEM, false, ALLOC "void f(void **o){ void *p=malloc(4); *o=p; }"},
    Case{"out_param_some_paths", "c", MEM, true,
         ALLOC "void f(void **o,int c){ void *p=malloc(4); if(c) *o=p; }"},
    Case{"stored_in_field", "c", MEM, false,
         ALLOC "struct S{void*b;};\nvoid f(struct S*s){ void *p=malloc(4); s->b=p; }"},
    Case{"stored_in_field_some_paths", "c", MEM, true,
         ALLOC "struct S{void*b;};\nvoid f(struct S*s,int c){ void *p=malloc(4); if(c) s->b=p; }"},
    Case{"stored_in_global", "c", MEM, false,
         ALLOC "void *g; void f(void){ void *p=malloc(4); g=p; }"},
    Case{"stored_in_global_some_paths", "c", MEM, true,
         ALLOC "void *g; void f(int c){ void *p=malloc(4); if(c) g=p; }"},
    Case{"given_to_unknown", "c", MEM, false,
         ALLOC "extern void take(void*); void f(void){ void *p=malloc(4); take(p); }"},
    Case{"given_to_unknown_some_paths", "c", MEM, true,
         ALLOC "extern void take(void*); void f(int c){ void *p=malloc(4); if(c) take(p); }"},
    Case{"plain_leak", "c", MEM, true, ALLOC "void f(void){ int *p=malloc(4); *p=1; }"},

    Case{"file_returned", "c", RES, false,
         STDIO "FILE* f(void){ FILE *p=fopen(\"a\",\"r\"); return p; }"},
    Case{"file_returned_some_paths", "c", RES, true,
         STDIO "FILE* f(int c){ FILE *p=fopen(\"a\",\"r\"); if(c) return 0; return p; }"},
    Case{"file_out_param", "c", RES, false,
         STDIO "void f(FILE **o){ FILE *p=fopen(\"a\",\"r\"); *o=p; }"},
    Case{"file_out_param_some_paths", "c", RES, true,
         STDIO "void f(FILE **o,int c){ FILE *p=fopen(\"a\",\"r\"); if(c) *o=p; }"},
    Case{"file_in_field", "c", RES, false,
         STDIO "struct S{FILE*h;};\nvoid f(struct S*s){ s->h=fopen(\"a\",\"r\"); }"},
    Case{"file_in_field_some_paths", "c", RES, true,
         STDIO "struct S{FILE*h;};\n"
               "void f(struct S*s,int c){ FILE*p=fopen(\"a\",\"r\"); if(c) s->h=p; }"},
    Case{"file_in_global", "c", RES, false, STDIO "FILE *g; void f(void){ g=fopen(\"a\",\"r\"); }"},
    Case{"file_in_global_some_paths", "c", RES, true,
         STDIO "FILE *g; void f(int c){ FILE *p=fopen(\"a\",\"r\"); if(c) g=p; }"},
    Case{"file_given_to_unknown", "c", RES, false,
         STDIO "extern void take(FILE*); void f(void){ take(fopen(\"a\",\"r\")); }"},
    Case{"file_given_to_unknown_some_paths", "c", RES, true,
         STDIO "extern void take(FILE*);\n"
               "void f(int c){ FILE*p=fopen(\"a\",\"r\"); if(c) take(p); }"},
    Case{"file_closed", "c", RES, false,
         STDIO "void f(void){ FILE *p=fopen(\"a\",\"r\"); if(p) fclose(p); }"},
    Case{"file_closed_through_alias", "c", RES, false,
         STDIO "void f(void){ FILE *p=fopen(\"a\",\"r\"); FILE *q=p; if(q) fclose(q); }"},
    Case{"file_early_return", "c", RES, true,
         STDIO "int f(int c){ FILE *p=fopen(\"a\",\"r\"); if(!p) return 1;\n"
               "if(c) return 2; fclose(p); return 0; }"},
    Case{"file_goto_cleanup", "c", RES, false,
         STDIO "int f(int c){ int rc=1; FILE *p=fopen(\"a\",\"r\"); if(!p) goto out;\n"
               "if(c) goto close; rc=0; close: fclose(p); out: return rc; }"},
    Case{"file_written_then_leaked", "c", RES, true,
         STDIO "void f(void){ FILE *p=fopen(\"a\",\"w\"); if(p) fputs(\"x\",p); }"},
    Case{"file_reopened_in_loop", "c", RES, true,
         STDIO "void f(int n){ int i; FILE *p=0; for(i=0;i<n;i++) p=fopen(\"a\",\"r\");\n"
               "if(p) fclose(p); }"},
    Case{"file_closed_in_loop", "c", RES, false,
         STDIO "void f(int n){ int i; for(i=0;i<n;i++){ FILE *p=fopen(\"a\",\"r\");\n"
               "if(p) fclose(p); } }"},
    Case{"file_closed_by_delete_owner", "cpp", RES, false,
         STDIO "struct G{ FILE* h; G(FILE* x):h(x){} ~G(){ fclose(h); } };\n"
               "void f(){ G g(fopen(\"a\",\"r\")); }"},
    Case{"descriptor_leak", "c", RES, true,
         "extern int open(const char*,int); void f(void){ int fd=open(\"a\",0); (void)fd; }"},
    Case{"descriptor_closed", "c", RES, false,
         "extern int open(const char*,int); extern int close(int);\n"
         "void f(void){ int fd=open(\"a\",0); if(fd<0) return; close(fd); }"},
    Case{"descriptor_open_failed", "c", RES, false,
         "extern int open(const char*,int); extern int close(int);\n"
         "int f(void){ int fd=open(\"a\",0); if(fd==-1) return 1; close(fd); return 0; }"},
    Case{"descriptor_closed_if_positive", "c", RES, false,
         "extern int open(const char*,int); extern int close(int);\n"
         "void f(void){ int fd=open(\"a\",0); if(fd>0) close(fd); }"},
    Case{"descriptor_returned", "c", RES, false,
         "extern int open(const char*,int); int f(void){ return open(\"a\",0); }"},
    Case{"descriptor_given_away", "c", RES, false,
         "extern int open(const char*,int); extern void take(int);\n"
         "void f(void){ int fd=open(\"a\",0); take(fd); }"},
    Case{"descriptor_given_some_paths", "c", RES, true,
         "extern int open(const char*,int); extern void take(int);\n"
         "void f(int c){ int fd=open(\"a\",0); if(c) take(fd); }"},
    Case{"descriptor_in_field", "c", RES, false,
         "extern int open(const char*,int); struct S{int fd;};\n"
         "void f(struct S*s){ s->fd=open(\"a\",0); }"});

} // namespace

// `return UNKNOWN(p);` is not in the IR, so the transfer cannot be seen.
KAGAMI_REVIEW_CASES(R08Incomplete,
                    Case{"incomplete_unit", "c", "LEAK", false,
                         "#include \"no_such_header.h\"\nextern void* malloc(unsigned long long);\n"
                         "void* f(void){ void* p=malloc(4); return UNKNOWN(p); }"},
                    Case{"complete_unit", "c", "LEAK", true,
                         "extern void* malloc(unsigned long long);\n"
                         "void f(void){ void* p=malloc(4); }"});
