// T-96: sizes and ownership through record members, parameters and globals.
// Every pattern has the code that must stay silent and its defective twin.
#include "review/support.h"

#define SHIFT "SHIFT_PROBLEM"

KAGAMI_REVIEW_CASES(
    T96Shifts,
    // The shift already happened: the amount is not negative afterwards.
    Case{"shifted_before", "c", SHIFT, false,
         "struct { int max; int root; int large; } g; extern void use(int);\n"
         "static void f(void){ g.large = 1 << g.root; if(g.max < 0) if(g.root < g.max)\n"
         "  use(1 << g.root); }\n"
         "void h(void){ f(); }"},
    Case{"not_shifted_before", "c", SHIFT, true,
         "struct { int max; int root; } g; extern void use(int);\n"
         "void f(void){ if(g.max < 0) if(g.root < g.max) use(1 << g.root); }"});

KAGAMI_REVIEW_CASES(T96Masks,
                    // `(4 - a) & 3` of an `a` in 1..3 is 1..3, not 0..3.
                    Case{"mask_keeps_the_value", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE", false,
                         "void f(unsigned x){ char b[4]; unsigned a=x&3; if(!a) return;\n"
                         "  unsigned n=(4-a)&3; b[4-n]=0; (void)b; }"},
                    Case{"mask_can_be_zero", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE", true,
                         "void f(unsigned x){ char b[4]; unsigned a=x&3; if(a) return;\n"
                         "  unsigned n=(4-a)&3; b[4-n]=0; (void)b; }"});

KAGAMI_REVIEW_CASES(T96Counters,
                    // A counter stepped by one after `j < N` is at most N, so `--j` steps back in.
                    Case{"stepped_back_after_loop", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE",
                         false,
                         "void f(int n, const char* s){ char b[64]; unsigned long j;\n"
                         "  for(j=0; j<sizeof(b) && n--; j++) b[j]=s[j];\n"
                         "  if(j==sizeof(b)) --j; b[j]=0; (void)b; }"},
                    Case{"not_stepped_back", "c", "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE", true,
                         "void f(const char* s){ char b[64]; unsigned long j;\n"
                         "  for(j=0; j<sizeof(b); j++) b[j]=s[j];\n"
                         "  b[j]=0; (void)b; }"});

#define IDS                                                                                        \
  "extern unsigned next(void); static unsigned ue(void){ return next() + next(); }\n"              \
  "struct S { int state; }; struct A { struct S sps[32]; };\n"

KAGAMI_REVIEW_CASES(
    T96SignedIndex,
    // An unsigned value read by another function and tested only from above.
    Case{"checked_only_above", "c", "BACKWARD_BUFFER_OVERFLOW", true,
         IDS "int f(struct A* a){ int id=ue(); if(id>=32) return -1; return a->sps[id].state; }"},
    Case{"checked_both_sides", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         IDS "int f(struct A* a){ int id=ue(); if(id<0||id>=32) return -1;\n"
             "  return a->sps[id].state; }"},
    Case{"unsigned_index", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         IDS "int f(struct A* a){ unsigned id=ue(); if(id>=32) return -1;\n"
             "  return a->sps[id].state; }"});

#define READ "extern int get(void); extern void use(const char*);\n"

KAGAMI_REVIEW_CASES(
    T96DataLoop,
    // Nothing but the data ends the loop.
    Case{"until_terminator", "c", "FORWARD_BUFFER_OVERFLOW", true,
         READ "void f(void){ char s[64]; int i=0; while(1){ s[i]=get(); if(!s[i]) break; i++; }\n"
              "  use(s); }"},
    Case{"until_newline", "c", "FORWARD_BUFFER_OVERFLOW", true,
         READ "void f(void){ char s[64]; int c,i=0; while((c=get())!='\\n') s[i++]=c; s[i]=0;\n"
              "  use(s); }"},
    Case{"counter_limited", "c", "FORWARD_BUFFER_OVERFLOW", false,
         READ
         "void f(void){ char s[64]; int i=0; while(i<63){ s[i]=get(); if(!s[i]) break; i++; }\n"
         "  s[63]=0; use(s); }"},
    Case{"limit_inside", "c", "FORWARD_BUFFER_OVERFLOW", false,
         READ "void f(void){ char s[64]; int c,i=0; while((c=get())!='\\n'){ if(i<63) s[i++]=c; }\n"
              "  s[i]=0; use(s); }"},
    Case{
        "other_counter", "c", "FORWARD_BUFFER_OVERFLOW", false,
        READ
        "void f(void){ char s[64]; int i=0, n=60; while(n--){ s[i]=get(); if(!s[i]) break; i++; }\n"
        "  use(s); }"});

#define COPY                                                                                       \
  "typedef __SIZE_TYPE__ size_t; extern void* memcpy(void*, const void*, size_t);\n"               \
  "extern void use(const void*);\n"                                                                \
  "struct F { char name[16]; unsigned namelen; };\n"

KAGAMI_REVIEW_CASES(
    T96Lengths,
    // The data says how long its own field is.
    Case{"length_from_data", "c", "FORWARD_BUFFER_OVERFLOW", true,
         COPY "void f(struct F* file, const unsigned char* p){ int len=p[1];\n"
              "  memcpy(file->name, p+2, len); file->namelen=len; }"},
    Case{"length_from_data_checked", "c", "FORWARD_BUFFER_OVERFLOW", false,
         COPY "void f(struct F* file, const unsigned char* p){ int len=p[1]; if(len>16) return;\n"
              "  memcpy(file->name, p+2, len); file->namelen=len; }"},
    Case{"length_from_data_checked_against_end", "c", "FORWARD_BUFFER_OVERFLOW", false,
         COPY "void f(struct F* file, const unsigned char* p, int max){ int len=p[1];\n"
              "  if(len>max) return; memcpy(file->name, p+2, len); file->namelen=len; }"},
    // The check is there but the condition lets a path around it.
    Case{"check_does_not_guard", "c", "FORWARD_BUFFER_OVERFLOW", true,
         COPY "void f(const unsigned char* p, unsigned n){ unsigned char d[20];\n"
              "  if(n>=4 || n<=20){ memcpy(d, p, n); use(d); } }"},
    Case{"check_guards", "c", "FORWARD_BUFFER_OVERFLOW", false,
         COPY "void f(const unsigned char* p, unsigned n){ unsigned char d[20];\n"
              "  if(n>=4 && n<=20){ memcpy(d, p, n); use(d); } }"},
    Case{"parameter_length", "c", "FORWARD_BUFFER_OVERFLOW", false,
         COPY "void f(const unsigned char* p, unsigned n){ unsigned char d[20];\n"
              "  memcpy(d, p, n); use(d); }"});

#define CACHE                                                                                      \
  "typedef __SIZE_TYPE__ size_t; extern void* calloc(size_t, size_t); extern void free(void*);\n"  \
  "struct C { void** entries; unsigned number; };\n"                                               \
  "void make(struct C* c, unsigned n){ c->number=n; c->entries=calloc(c->number, "                 \
  "sizeof(void*));\n"                                                                              \
  "}\n"

KAGAMI_REVIEW_CASES(
    T96Members,
    // `entries` holds `number` elements wherever the two are seen.
    Case{"equal_to_count", "c", "OFF_BY_ONE", true,
         CACHE "void put(struct C* c, unsigned i, void* p){ if(i>c->number) return;\n"
               "  c->entries[i]=p; }"},
    Case{"below_count", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         CACHE "void put(struct C* c, unsigned i, void* p){ if(i>=c->number) return;\n"
               "  c->entries[i]=p; }"},
    Case{"written_apart", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         CACHE "void grow(struct C* c){ c->number++; }\n"
               "void put(struct C* c, unsigned i, void* p){ if(i>c->number) return;\n"
               "  c->entries[i]=p; }"},
    Case{"set_from_elsewhere", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         CACHE "void take(struct C* c, void** e){ c->entries=e; }\n"
               "void put(struct C* c, unsigned i, void* p){ if(i>c->number) return;\n"
               "  c->entries[i]=p; }"},
    Case{"one_more_allocated", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
         "struct S { char* s; int len; };\n"
         "void make(struct S* s, int n){ s->len=n; s->s=malloc(s->len+1); }\n"
         "void end(struct S* s, int i){ if(i>s->len) return; s->s[i]=0; }"});

KAGAMI_REVIEW_CASES(
    T96SignedAddress,
    Case{"address_checked_only_above", "c", "BACKWARD_BUFFER_OVERFLOW", true,
         IDS "int f(struct A* a){ int id=ue(); struct S* s; if(id>=32) return -1;\n"
             "  s=&a->sps[id]; return s->state; }"},
    // Sixteen bits cannot read a number that wraps.
    Case{"narrow_reader", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         "extern unsigned rb16(void); struct S { int state; }; struct A { struct S sps[32]; };\n"
         "int f(struct A* a){ int id=rb16(); if(id>=32) return -1; return a->sps[id].state; }"});

KAGAMI_REVIEW_CASES(
    T96Narrow,
    // Four bits cannot read a number that wraps, also through a wrapper.
    Case{"bit_count", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         "extern unsigned read_int(void* bs, unsigned n); struct S { int state; };\n"
         "struct A { struct S sps[32]; };\n"
         "static unsigned logged(void* bs, unsigned n){ return read_int(bs, n); }\n"
         "int f(struct A* a, void* bs){ int id=logged(bs, 4); if(id>=16) return -1;\n"
         "  return a->sps[id].state; }"},
    Case{"computed_length_bounded", "c", "FORWARD_BUFFER_OVERFLOW", false,
         "typedef __SIZE_TYPE__ size_t; extern void* memcpy(void*, const void*, size_t);\n"
         "extern void use(const void*);\n"
         "void f(const unsigned char* p, unsigned n, unsigned k){ unsigned char t[4];\n"
         "  unsigned s=n-k; if(s>=4) s&=3; if(s){ memcpy(t, p, s); use(t); } }"},
    Case{"masked_length", "c", "FORWARD_BUFFER_OVERFLOW", false,
         "typedef __SIZE_TYPE__ size_t; extern void* memcpy(void*, const void*, size_t);\n"
         "extern void use(const void*);\n"
         "void f(const unsigned char* p, unsigned s){ unsigned char t[4];\n"
         "  if(s>=4) s&=3; if(s){ memcpy(t, p, s); use(t); } }"});

KAGAMI_REVIEW_CASES(
    T96MemberBytes,
    // A constant index and a length in bytes, not only an index in elements.
    Case{"past_constant_count", "c", "FORWARD_BUFFER_OVERFLOW", true,
         "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
         "extern void* memset(void*, int, size_t); struct S { char* s; int len; };\n"
         "void make(struct S* s){ s->len=8; s->s=malloc(s->len); }\n"
         "void end(struct S* s){ if(s->len==8) memset(s->s, 0, 9); }"},
    Case{"within_constant_count", "c", "FORWARD_BUFFER_OVERFLOW", false,
         "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
         "extern void* memset(void*, int, size_t); struct S { char* s; int len; };\n"
         "void make(struct S* s){ s->len=8; s->s=malloc(s->len); }\n"
         "void end(struct S* s){ if(s->len==8) memset(s->s, 0, 8); }"});
