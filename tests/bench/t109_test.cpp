// T-109: sizes of buffers held in members, and sizes known only as a symbol.
// Every pattern has the code that must stay silent and its defective twin.
#include "review/support.h"

#include "backend/parallel.h"

#define OVER "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE|BUFFER_OVERFLOW|OUT_OF_BOUNDS"

#define CACHE                                                                                      \
  "typedef __SIZE_TYPE__ size_t; extern void* calloc(size_t, size_t);\n"                           \
  "struct cache { unsigned number; void** entries; };\n"                                           \
  "struct cache* make(unsigned n){ struct cache* c = calloc(1, sizeof *c); if(!c) return 0;\n"     \
  "  c->number = n; c->entries = calloc(c->number, sizeof(void*)); return c; }\n"

// A library: the pairing is learnt from the unit's allocation.
#define SLOTS                                                                                      \
  "typedef __SIZE_TYPE__ size_t; extern void* calloc(size_t, size_t);\n"                           \
  "typedef struct { unsigned number; void** entries; } C; typedef struct { C glyph[10]; } G;\n"    \
  "G* make(unsigned n){ G* g = calloc(1, sizeof *g); if(!g) return 0;\n"                           \
  "  for(int i=0;i<10;i++){ g->glyph[i].number = n;\n"                                             \
  "    g->glyph[i].entries = calloc(g->glyph[i].number, sizeof(void*)); } return g; }\n"

// The records of an array, picked by a number that is not known.
KAGAMI_REVIEW_CASES(
    T109Slots,
    Case{"one_past_the_count", "c", OVER, true,
         SLOTS "void put(G* g, unsigned id, unsigned i, void* p){ if(id > 9) return;\n"
               "  if(i > g->glyph[id].number) return; g->glyph[id].entries[i] = p; }"},
    Case{"below_the_count", "c", OVER, false,
         SLOTS "void put(G* g, unsigned id, unsigned i, void* p){ if(id > 9) return;\n"
               "  if(i >= g->glyph[id].number) return; g->glyph[id].entries[i] = p; }"},
    Case{"count_of_another", "c", OVER, false,
         SLOTS "void put(G* g, unsigned id, unsigned j, unsigned i, void* p){ if(id > 9 || j > 9) "
               "return;\n"
               "  if(i > g->glyph[j].number) return; g->glyph[id].entries[i] = p; }"},
    Case{"index_moved_on", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         SLOTS
         "extern void other(void*);\n"
         "int f(G* g, unsigned id, unsigned i){ if(id > 8) return 0;\n"
         "  if(i > g->glyph[id].number) return 0; id++; return g->glyph[id].entries[i] != 0; }"},
    Case{"zero_then_next", "c", "DIV_BY_ZERO", false,
         SLOTS "extern void other(void*);\n"
               "int f(G* g, unsigned id){ if(id > 8) return 0;\n"
               "  if(g->glyph[id].number == 0) id++; return 10 / g->glyph[id].number; }"},
    Case{"zero_then_unknown_call", "c", "DIV_BY_ZERO", false,
         SLOTS "extern void other(void*);\n"
               "int f(G* g, unsigned id){ if(id > 8) return 0;\n"
               "  if(g->glyph[id].number == 0) other(g); return 10 / g->glyph[id].number; }"},
    Case{"zero_kept", "c", "DIV_BY_ZERO", true,
         SLOTS
         "extern void other(void*);\n"
         "int f(G* g, unsigned id){ if(id > 8) return 0;\n"
         "  int n = 1; if(g->glyph[id].number == 0) n = 2; return n / g->glyph[id].number; }"},
    Case{"same_test_of_the_next", "c", "DEAD_ERROR_CHECK|DEADCODE", false,
         SLOTS "extern void other(void*);\n"
               "int f(G* g, unsigned id){ if(id > 8) return 0;\n"
               "  if(g->glyph[id].number == 3) return 1; id++; if(g->glyph[id].number == 3) return "
               "2; return 0; }"});

KAGAMI_REVIEW_CASES(
    T109Members,
    Case{"one_past_the_count", "c", OVER, true,
         CACHE "void put(struct cache* c, unsigned i, void* g){ if(i > c->number) return;\n"
               "  c->entries[i] = g; }"},
    Case{"below_the_count", "c", OVER, false,
         CACHE "void put(struct cache* c, unsigned i, void* g){ if(i >= c->number) return;\n"
               "  c->entries[i] = g; }"},
    Case{"loop_includes_the_count", "c", OVER, true,
         CACHE "void clear(struct cache* c){ for(unsigned i = 0; i <= c->number; i++)\n"
               "  c->entries[i] = 0; }"},
    Case{"loop_below_the_count", "c", OVER, false,
         CACHE "void clear(struct cache* c){ for(unsigned i = 0; i < c->number; i++)\n"
               "  c->entries[i] = 0; }"});

#define BLOCK                                                                                      \
  "typedef __SIZE_TYPE__ size_t; extern void* calloc(size_t, size_t);\n"                           \
  "extern void* malloc(size_t); extern void free(void*); extern void sink(unsigned);\n"

KAGAMI_REVIEW_CASES(T109Order,
                    Case{"next_element", "c", OVER, true,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                               "  for(int i=0;i<n;i++) sink(b[i+1]); free(b); }"},
                    Case{"next_element_guarded", "c", OVER, false,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                               "  for(int i=0;i+1<n;i++) sink(b[i+1]); free(b); }"},
                    Case{"one_fewer", "c", OVER, false,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                               "  for(int i=0;i<n-1;i++) sink(b[i+1]); free(b); }"},
                    Case{"room_for_one_more", "c", OVER, false,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n+1,1); if(!b) return;\n"
                               "  for(int i=0;i<n;i++) sink(b[i+1]); free(b); }"},
                    Case{"wide_read_at_a_byte", "c", OVER, true,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                               "  for(int i=0;i<n;i++) sink(*(unsigned*)(b+i)); free(b); }"},
                    // `len` is a multiple of four where the loop steps by four.
                    Case{"stepped_by_four", "c", OVER, false,
                         BLOCK "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                               "  for(int i=0;i<n;i+=4) sink(b[i+3]); free(b); }"},
                    Case{"last_one_skipped", "c", OVER, false,
                         BLOCK
                         "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                         "  for(int i=0;i<n;i++){ if(i == n-1) break; sink(b[i+1]); } free(b); }"},
                    Case{"parity_tested", "c", OVER, false,
                         BLOCK
                         "void f(int n){ unsigned char* b = calloc(n,1); if(!b) return;\n"
                         "  for(int i=0;i<n;i++){ if(i % 2) continue; sink(b[i+1]); } free(b); }"});

#define WIDE                                                                                       \
  "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t); extern void free(void*);\n"          \
  "typedef unsigned short u16; typedef unsigned u32; struct R { int a, b; };\n"

KAGAMI_REVIEW_CASES(
    T109Narrow,
    Case{"sized_in_a_narrow_type", "c", OVER, true,
         WIDE "void f(u32 number){ u16 count = number*2; struct R* p = malloc(sizeof *p * count);\n"
              "  if(!p) return; for(u32 i=0;i<number;i++) p[i].a = 1; free(p); }"},
    Case{"sized_wide", "c", OVER, false,
         WIDE "void f(u32 number){ u32 count = number*2; struct R* p = malloc(sizeof *p * count);\n"
              "  if(!p) return; for(u32 i=0;i<number;i++) p[i].a = 1; free(p); }"},
    Case{"number_tested_small", "c", OVER, false,
         WIDE "void f(u32 number){ if(number > 100) return; u16 count = number*2;\n"
              "  struct R* p = malloc(sizeof *p * count); if(!p) return;\n"
              "  for(u32 i=0;i<number;i++) p[i].a = 1; free(p); }"});

#define READ                                                                                       \
  BLOCK "typedef struct F FILE; extern int getc(FILE*);\n"                                         \
        "extern void* memcpy(void*, const void*, size_t);\n"                                       \
        "struct nb { unsigned a, b, c, d; };\n"                                                    \
        "static void get(unsigned char* data, struct nb* r){ memcpy(r, data, 16); }\n"

KAGAMI_REVIEW_CASES(
    T109Least,
    Case{"callee_reads_more_than_the_least", "c", OVER, true,
         READ "int f(int size){ struct nb h; unsigned char* d; if(size < 1) return 0;\n"
              "  d = calloc(1, size+1); if(!d) return 0; get(d, &h); free(d); return h.a; }"},
    Case{"least_is_enough", "c", OVER, false,
         READ "int f(int size){ struct nb h; unsigned char* d; if(size < 15) return 0;\n"
              "  d = calloc(1, size+1); if(!d) return 0; get(d, &h); free(d); return h.a; }"},
    Case{"input_never_tested", "c", OVER, true,
         READ "int f(FILE* in){ int n = getc(in); char* p = malloc(n); if(!p) return 0;\n"
              "  int r = p[3]; free(p); return r; }"},
    Case{"input_tested", "c", OVER, false,
         READ "int f(FILE* in){ int n = getc(in); if(n < 4) return 0; char* p = malloc(n);\n"
              "  if(!p) return 0; int r = p[3]; free(p); return r; }"},
    // Nothing says that the caller's `n` can be small.
    Case{"parameter_alone", "c", OVER, false,
         READ "int f(unsigned n){ char* p = malloc(n); if(!p) return 0; int r = p[3]; free(p);\n"
              "  return r; }"});
