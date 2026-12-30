// T-97a: wrong buffer reports seen on real code. Every pattern has the code that
// must stay silent and its defective twin, which must be reported.
#include "review/support.h"

#define LIBC                                                                                       \
  "typedef __SIZE_TYPE__ size_t;\n"                                                                \
  "extern size_t strlen(const char*); extern int sprintf(char*, const char*, ...);\n"              \
  "extern int get(void); extern void use(const void*);\n"

#define FWD "FORWARD_BUFFER_OVERFLOW"
#define BWD "BACKWARD_BUFFER_OVERFLOW"
#define OBO "OFF_BY_ONE"
#define ANY FWD "|" BWD "|" OBO

KAGAMI_REVIEW_CASES(T97Values,
                    // `n > 0 || n == 0` is how `n >= 0` is written where the latter would warn.
                    Case{"not_negative_test", "c", ANY, false,
                         "char a[4];\n"
                         "void f(unsigned plen){ if(32<plen) return; unsigned n=(plen+7)/8;\n"
                         "  if(n>0 || n==0){ if(plen%8) a[n-1]=0; } }"},
                    Case{"tested_for_zero", "c", ANY, true,
                         "char a[4];\n"
                         "void f(unsigned n){ if(n>4) return; if(n==0 || n>1) a[n-1]=0; }"},
                    // x - x is 0, also before anything moved x.
                    Case{"difference_of_itself", "c", ANY, false,
                         "typedef unsigned long long u64;\n"
                         "int f(u64 from){ char b[16]; u64 s=from;\n"
                         "  if(s-from>1){ const char*p=b+s-2-from; return p[0]; } return 0; }"},
                    Case{"difference_not_tested", "c", BWD, true,
                         "typedef unsigned long long u64;\n"
                         "int f(u64 from){ char b[16]; u64 s=from;\n"
                         "  if(s-from<1){ const char*p=b+s-2-from; return p[0]; } return 0; }"},
                    // Signed arithmetic does not wrap: the loop is never entered.
                    Case{"signed_limit_below_counter", "c", ANY, false,
                         LIBC "void f(void){ int a[256]; int n=get(); if(n>200) return; if(n<=0)\n"
                              "  for(int j=0;j<n-1;j++) a[j]=1;\n"
                              "  use(a); }"},
                    Case{"signed_index_below_zero", "c", BWD, true,
                         LIBC
                         "void f(void){ int a[256]; int n=get(); if(n<=0) a[n-1]=1; use(a); }"});

KAGAMI_REVIEW_CASES(
    T97PointerOrder,
    Case{"above_the_start", "c", ANY, false,
         "void f(int n){ char b[64]; if(n<1||n>60) return; char*s=b+n-2; if(s>b) *s=0; }"},
    Case{"not_compared", "c", BWD, true,
         "void f(int n){ char b[64]; if(n<1||n>60) return; char*s=b+n-2; *s=0; }"},
    Case{"trim_zeros", "c", ANY, false,
         LIBC "void f(double y){ char t[64]; char*s; sprintf(t,\"%.1f\",y);\n"
              "  for(s=t+strlen(t)-1; s>t && *s=='0'; s--) *s=0;\n"
              "  if(*s=='.') *s=0; use(t); }"},
    Case{"trim_past_the_start", "c", BWD, true,
         "void f(void){ char t[64]; t[0]=0; char*s=t-1; if(*s=='.') *s=0; }"});

KAGAMI_REVIEW_CASES(
    T97Rows,
    // A block or a pointer cast to rows holds as many as there are bytes.
    Case{"rows_in_block", "c", ANY, false,
         LIBC "extern void* malloc(size_t); extern void* memcpy(void*, const void*, size_t);\n"
              "void f(void){ char*b=malloc(64); if(!b) return; int(*r)[2]=(int(*)[2])b;\n"
              "  memcpy(r[1], r[0], sizeof *r); r[2][1]=0; use(b); }"},
    Case{"row_past_block", "c", FWD, true,
         LIBC "extern void* malloc(size_t); extern void* memcpy(void*, const void*, size_t);\n"
              "void f(void){ char*b=malloc(8); if(!b) return; int(*r)[2]=(int(*)[2])b;\n"
              "  memcpy(r[1], r[0], sizeof *r); use(b); }"},
    Case{"rows_of_parameter", "c", ANY, false,
         LIBC "extern void* memcpy(void*, const void*, size_t);\n"
              "void f(int(*r)[2]){ memcpy(r[1], r[0], sizeof *r); r[2][0]=0; }"},
    Case{"past_one_row", "c", FWD, true, "void f(int(*r)[2]){ (*r)[2]=0; }"},
    // The two parts of a position cannot both be at their largest.
    Case{"correlated_parts", "c", ANY, false,
         "void f(int pad, const char*in){ char b[16]; if(pad<=0||pad>16) return;\n"
         "  char*p=b+16-pad; for(int i=0;i<pad;i++) p[i]=in[i]; }"},
    Case{"parts_past_the_end", "c", FWD, true,
         "void f(int pad){ char b[16]; if(pad<0||pad>16) return; char*p=b+pad; p[8]=0; }"});

KAGAMI_REVIEW_CASES(
    T97OffByOne,
    // The loop does not index by its counter.
    Case{"counter_without_index", "c", ANY, false,
         "int f(void){ unsigned short m[4][3]; int c,s=0; for(c=0;c<4;c++) s+=c; (void)m; return "
         "s; }"},
    Case{"bound_alone", "c", OBO, true,
         "int f(void){ int b[8]; int s=0; for(int i=0;i<=8;i++) s+=i; (void)b; return s; }"},
    // `MAX - 1` says what it means.
    Case{"constant_minus_one", "c", ANY, false,
         "void f(void){ char x; int b[8]; for(int i=0;i<8-1;i++) b[i]=0; b[7]=0; (void)x; }"},
    Case{"length_minus_one", "c", OBO, true,
         "void f(void){ int b[8]; int n=8; for(int i=0;i<n-1;i++) b[i]=0; (void)b; }"},
    // `T tail[1]` stands for a longer array.
    Case{"trailing_array", "c", ANY, false,
         "struct m { int n; int tail[1]; };\n"
         "void f(struct m*p){ for(int i=0;i<2;i++) p->tail[i]=0; }"},
    Case{"member_array", "c", OBO, true,
         "struct m { int tail[2]; int n; };\n"
         "void f(struct m*p){ for(int i=0;i<=2;i++) p->tail[i]=0; }"});

KAGAMI_REVIEW_CASES(
    T97Block,
    // A block handed to a callee is not the size of a row it was cast to.
    Case{"cast_block_escaped", "c", ANY, false,
         LIBC "extern void* malloc(size_t); extern void* memcpy(void*, const void*, size_t);\n"
              "void f(int n){ char*b=malloc(64*(n*3+6)); use(b);\n"
              "  int(*r)[16]=(int(*)[16])b; char(*h)[8]=(char(*)[8])(b+64*(n*2+6));\n"
              "  for(int i=0;i<n;i++){ memcpy(r[1], r[0], sizeof *r); h[0][1]=0; } }"});

KAGAMI_REVIEW_CASES(
    T97Literal,
    // `""[0]` is the NUL, so the loop that stands on it ends there.
    Case{"empty_string_ends", "c", ANY, false,
         LIBC
         "int step(const char*); extern const char* dir(void);\n"
         "void f(void){ const char*d=dir(); const char*p; if(d) p=d; else p=\"\";\n"
         "  for(;;){ int n=step(p); if(n<=0 || p[0]=='\\0') break; p+=n; if(p[0]=='/') p++; } }"},
    Case{"past_empty_string", "c", FWD, true, "int f(void){ const char*p=\"\"; return p[1]; }"});

KAGAMI_REVIEW_CASES(
    T97Loops,
    // A loop that did not run is no evidence that its limit is 0.
    Case{"last_after_loop", "c", ANY, false,
         "void f(int w){ char b[64]; if(w>64) return; int j; for(j=0;j<w-1;j++) b[j]=0; b[w-1]=1; "
         "}"},
    Case{"last_after_test", "c", BWD, true,
         "void f(int w){ char b[64]; if(w>0) return; b[w-1]=1; }"},
    // strlen in a loop writes nothing: what was tested before stays.
    Case{"first_argument_tested", "c", ANY, false,
         LIBC "void f(char**argv){ char b[64]; char*d=b; const char*s; char**p=argv; int n=0;\n"
              "  if(*p==0) return; while(*p) n+=strlen(*p++); if(n>=64) return; p=argv;\n"
              "  while((s=*p++)!=0){ while((*d++=*s++)!=0); d[-1]=' '; } d[-1]=0; use(b); }"},
    Case{"nothing_copied", "c", BWD, true, "void f(void){ char b[64]; char*d=b; d[-1]=0; }"});

KAGAMI_REVIEW_CASES(
    T97Counter,
    // A counter from 0 that only goes up is never negative, also in the loop
    // summary: `plane != 0` does not make it -1.
    Case{"counter_stays_positive", "c", ANY, false,
         "extern int step(void); struct F { int chroma; int data[8]; };\n"
         "int f(struct F*m){ int s=0; for(int k=0;k<(m->chroma?3:1);k++){\n"
         "  int w=k==0?8:4; int v=m->data[k]; step(); s+=w+v+m->data[k]; } return s; }"},
    Case{
        "counter_going_down", "c", BWD, true,
        "int f(int n){ int a[8]={0}; int i=0; int s=0; for(;n>0;n--){ s+=a[i]; i--; } return s; }"},
    // The arithmetic and the guard cannot both hold.
    Case{"contradicting_guard", "c", ANY, false,
         LIBC
         "extern unsigned size_of(void); extern void* memcpy(void*, const void*, size_t);\n"
         "void f(int n){ char h[64]; unsigned at=0, x=size_of(); if(x && at+x<=64) use(h); at+=x;\n"
         "  for(int j=0;j<n;j++){ if(at<=60) memcpy(h+at,\"ab\",2); at+=4;\n"
         "    if(at<=60) memcpy(h+at,\"cdef\",4); at+=4; } use(h); }"},
    Case{"guard_too_weak", "c", FWD, true,
         LIBC
         "extern void* memcpy(void*, const void*, size_t);\n"
         "void f(void){ char h[64]; unsigned at=62; if(at<=64) memcpy(h+at,\"abc\",4); use(h); }"});

KAGAMI_REVIEW_CASES(
    T97Moved,
    // `&p[0]` after `p` moved on is another place: the same check is not redundant.
    Case{"check_again_after_moving", "c", "DEAD_ERROR_CHECK", false,
         "extern const unsigned char* last(void); int use(int);\n"
         "int f(const unsigned char*p, int n){ const unsigned char*end=last(); p+=n;\n"
         "  if(!(&p[0]<=end-4)) return -1; p+=4;\n"
         "  if(!(&p[0]<=end-4)) return -1; return use(p[0]); }"},
    Case{"check_again_in_place", "c", "DEAD_ERROR_CHECK", true,
         "int f(int n){ if(n<0) return -1; if(n<0) return -1; return n; }"});

KAGAMI_REVIEW_CASES(
    T97Calls,
    // The callee's own guard holds for the caller's value too.
    Case{"callee_guard", "c", ANY, false,
         "static int m(int i){ static const short v[]={5,4,4,4}; if(i<4) return v[i]; return 4; }\n"
         "void f(int*map){ for(int i=0;i<256;i++) if(map[i]==0) map[i]=m(i); }"},
    Case{"callee_guard_too_weak", "c", FWD, true,
         "static int m(int i){ static const short v[]={5,4,4,4}; if(i<5) return v[i]; return 4; }\n"
         "void f(int*map){ for(int i=0;i<256;i++) if(map[i]==0) map[i]=m(i); }"},
    // A block of `3 * nd` elements and `nd == 0`: the loop over it is not entered.
    Case{"block_emptied_by_a_skipped_loop", "c", ANY, false,
         "extern void* calloc(unsigned long, unsigned long); extern unsigned sector(void);\n"
         "extern int rd(int); struct D { long x, y; };\n"
         "void f(void){ unsigned nd=sector()/16, len=3*nd; struct D*t=calloc(len,sizeof(*t));\n"
         "  if(!t) return; for(unsigned j=0;j<nd;j++) if(rd(j)) return;\n"
         "  for(unsigned i=0;i<len;i++) t[i].y=1; }"},
    Case{"block_written_past_its_end", "c", FWD, true,
         "extern void* calloc(unsigned long, unsigned long);\n"
         "struct D { long x, y; };\n"
         "void f(void){ struct D*t=calloc(3,sizeof(*t)); if(!t) return;\n"
         "  for(unsigned i=0;i<=3;i++) t[i].y=1; }"});

KAGAMI_REVIEW_CASES(
    T97Shift,
    // `1 << (3 * level)` with level 3 or 4 is at least 512: a loop up to it
    // does not end after two rounds.
    Case{"shifted_size", "c", ANY, false,
         "extern void* calloc(unsigned long, unsigned long);\n"
         "static int count(int level,int*n){ if(level<1||level>6) return 1; *n=1<<(3*level); "
         "return 0; }\n"
         "void f(int level){ int n; if(level<3||level>4) return; if(count(level,&n)) return;\n"
         "  int*a=calloc(n,4); if(!a) return; for(int i=0;i<n;i++) a[i]=0;\n"
         "  for(int i=0;i<64;i++) if(a[i]>0) a[i]/=2; }"},
    Case{"shifted_size_too_small", "c", FWD, true,
         "extern void* calloc(unsigned long, unsigned long);\n"
         "void f(int level){ if(level<0||level>1) return; int*a=calloc(1<<(3*level),4); if(!a) "
         "return;\n"
         "  a[8]=1; }"});

KAGAMI_REVIEW_CASES(
    T97Derived,
    // The first call finds the level to be 0 and counts it down; that -1 is no
    // more evidence than the test it comes from.
    Case{"counted_down_in_callee", "c", BWD, false,
         "struct W { int level; int nb[10]; };\n"
         "static void footer(struct W*w){ if(w->level) w->nb[w->level-1]++; w->level--; }\n"
         "void show(struct W*w){ footer(w); footer(w); }"},
    Case{"set_below_zero_before_calls", "c", BWD, true,
         "struct W { int level; int nb[10]; };\n"
         "static void footer(struct W*w){ if(w->level) w->nb[w->level-1]++; w->level--; }\n"
         "void show(struct W*w){ w->level=0; footer(w); footer(w); }"});

KAGAMI_REVIEW_CASES(
    T97Mask,
    // `(4 - align) & 3` of an `align` found to be 0 is 0.
    Case{"mask_of_known_value", "c", ANY, false,
         "void f(int align){ char t[4]; int a; align&=3; a=(4-align)&3; if(!align) t[a+3]=0; }"},
    Case{"mask_past_the_end", "c", FWD, true,
         "void f(int align){ char t[4]; int a; align&=3; a=(4-align)&3; if(!align) t[a+4]=0; }"});
