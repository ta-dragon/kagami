// T-103: arrays of a fixed size indexed up to a member or global that nothing stops.
// Every pattern has the defective code and correct code that looks like it.
#include "review/support.h"

#include "backend/parallel.h"

#define BUF "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE"

#define CLAMP                                                                                      \
  "struct P { int colors; int other; };\n"                                                         \
  "int clamped(struct P* p, const int* v){ int s[4]={0};\n"                                        \
  "  for(int c=0; c<p->colors && c<4; c++) s[c]+=v[c]; return s[0]; }\n"

KAGAMI_REVIEW_CASES(
    T103Clamp,
    // Another loop over the same number stops at the size of the array.
    Case{"bounded_by_the_member_only", "c", BUF, true,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0};\n"
               "  for(int c=0; c<p->colors; c++) s[c]+=v[c]; return s[0]; }"},
    Case{"clamped_here_too", "c", BUF, false,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0};\n"
               "  for(int c=0; c<p->colors && c<4; c++) s[c]+=v[c]; return s[0]; }"},
    Case{"member_checked_first", "c", BUF, false,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0}; if(p->colors>4) return 0;\n"
               "  for(int c=0; c<p->colors; c++) s[c]+=v[c]; return s[0]; }"},
    Case{"larger_array", "c", BUF, false,
         CLAMP "int f(struct P* p, const int* v){ int s[16]={0};\n"
               "  for(int c=0; c<p->colors; c++) s[c]+=v[c]; return s[0]; }"},
    // `min(n, 4)` limits what it yields, not `n`.
    Case{"only_a_copy_is_limited", "c", BUF, true,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0}; int m=p->colors<4?p->colors:4;\n"
               "  for(int c=0; c<p->colors; c++) s[c]+=v[c]; return s[0]+m; }"},
    Case{"left_early_in_the_loop", "c", BUF, false,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0};\n"
               "  for(int c=0; c<p->colors; c++){ if(c>=4) break; s[c]+=v[c]; } return s[0]; }"},
    Case{"another_member", "c", BUF, false,
         CLAMP "int f(struct P* p, const int* v){ int s[4]={0};\n"
               "  for(int c=0; c<p->other; c++) s[c]+=v[c]; return s[0]; }"});

#define IN                                                                                         \
  "typedef unsigned char u8; typedef struct FILE FILE; extern int getc(FILE*);\n"                  \
  "struct M { int kind; int n; };\n"                                                               \
  "static const char names[6]={1,2,3,4,5,6};\n"

KAGAMI_REVIEW_CASES(
    T103Member,
    // A member that holds what was read and that nothing in the file tests.
    Case{"member_read_from_input", "c", BUF, true,
         IN "void load(struct M* m, FILE* f){ m->kind=getc(f); }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"member_from_bytes", "c", BUF, true,
         IN "void load(struct M* m, const u8* p){ m->kind=p[0]<<8 | p[1]; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"tested_where_set", "c", BUF, false,
         IN
         "int load(struct M* m, FILE* f){ m->kind=getc(f); if(m->kind>=6) return -1; return 0; }\n"
         "int f(struct M* m){ return names[m->kind]; }"},
    Case{"tested_before_set", "c", BUF, false,
         IN "void load(struct M* m, FILE* f){ int v=getc(f); if(v<0||v>5) v=0; m->kind=v; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"checked_by_another_function", "c", BUF, false,
         IN "void load(struct M* m, FILE* f){ m->kind=getc(f); }\n"
            "int valid(struct M* m){ return m->kind>=0 && m->kind<6; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"masked_where_set", "c", BUF, false,
         IN "void load(struct M* m, const u8* p){ m->kind=p[0]&3; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"remainder_here", "c", BUF, false,
         IN "void load(struct M* m, FILE* f){ m->kind=getc(f); }\n"
            "int f(struct M* m){ return names[(unsigned)m->kind%6]; }"},
    Case{"switched_over", "c", BUF, false,
         IN "void load(struct M* m, FILE* f){ m->kind=getc(f); }\n"
            "int f(struct M* m){ switch(m->kind){ case 0: case 1: return names[m->kind]; }\n"
            "  return 0; }"},
    Case{"tested_against_an_enumerator", "c", BUF, false,
         IN "enum { KINDS = 6 };\n"
            "int load(struct M* m, FILE* f){ m->kind=getc(f); return m->kind<KINDS; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"bytes_counted_by_a_read", "c", BUF, false,
         IN
         "extern long read(int, void*, unsigned long); void load(struct M* m, int fd, char* b){\n"
         "  m->kind=read(fd,b,5); }\n"
         "int f(struct M* m){ return names[m->kind]; }"},
    Case{"set_by_the_program", "c", BUF, false,
         IN "void load(struct M* m, int k){ m->kind=k; }\n"
            "int f(struct M* m){ return names[m->kind]; }"},
    Case{"table_of_256", "c", BUF, false,
         IN "static const char all[256]; void load(struct M* m, const u8* p){ m->kind=p[0]; }\n"
            "int f(struct M* m){ return all[m->kind]; }"},
    Case{"loop_to_member_from_input", "c", BUF, true,
         IN "void load(struct M* m, FILE* f){ m->n=getc(f); }\n"
            "int f(struct M* m){ int s[4]={0}; for(int c=0; c<m->n; c++) s[c]++; return s[0]; }"},
    Case{"loop_to_a_constant", "c", BUF, false,
         IN "#define N 4\nvoid load(struct M* m, FILE* f){ m->n=getc(f); }\n"
            "int f(struct M* m){ int s[N]={0}; for(int c=0; c<N && c<m->n; c++) s[c]++;\n"
            "  return s[0]; }"});
