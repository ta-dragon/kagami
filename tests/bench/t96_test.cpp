// T-96: sizes and ownership through record members, parameters and globals.
// Every pattern has the code that must stay silent and its defective twin.
#include "review/support.h"

#include "backend/parallel.h"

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

// A pairing speaks only for a program that was read whole.
#define MAIN "int main(void){ return 0; }\n"
#define CACHE                                                                                      \
  MAIN "typedef __SIZE_TYPE__ size_t; extern void* calloc(size_t, size_t); extern void "           \
       "free(void*);\n"                                                                            \
       "struct C { void** entries; unsigned number; };\n"                                          \
       "void make(struct C* c, unsigned n){ c->number=n; c->entries=calloc(c->number, "            \
       "sizeof(void*));\n"                                                                         \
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
         MAIN "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
              "struct S { char* s; int len; };\n"
              "void make(struct S* s, int n){ s->len=n; s->s=malloc(s->len+1); }\n"
              "void end(struct S* s, int i){ if(i>s->len) return; s->s[i]=0; }"},
    // Other code of a library may write either member: what the unit shows is
    // what the code means, reported as less sure (T-109).
    Case{"library_unit", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", true,
         "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
         "struct S { char* s; int len; };\n"
         "void make(struct S* s, int n){ s->len=n; s->s=malloc(s->len); }\n"
         "void end(struct S* s, int i){ if(i>s->len) return; s->s[i]=0; }"},
    Case{"record_read_as_bytes", "c", "OFF_BY_ONE|FORWARD_BUFFER_OVERFLOW", false,
         CACHE "extern long read(int, void*, size_t);\n"
               "void load(struct C* c){ read(0, c, sizeof(*c)); }\n"
               "void put(struct C* c, unsigned i, void* p){ if(i>c->number) return;\n"
               "  c->entries[i]=p; }"});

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
         MAIN "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
              "extern void* memset(void*, int, size_t); struct S { char* s; int len; };\n"
              "void make(struct S* s){ s->len=8; s->s=malloc(s->len); }\n"
              "void end(struct S* s){ if(s->len==8) memset(s->s, 0, 9); }"},
    Case{"within_constant_count", "c", "FORWARD_BUFFER_OVERFLOW", false,
         MAIN "typedef __SIZE_TYPE__ size_t; extern void* malloc(size_t);\n"
              "extern void* memset(void*, int, size_t); struct S { char* s; int len; };\n"
              "void make(struct S* s){ s->len=8; s->s=malloc(s->len); }\n"
              "void end(struct S* s){ if(s->len==8) memset(s->s, 0, 8); }"});

#define OVER "FORWARD_BUFFER_OVERFLOW"
// The shape of a captured-length macro: what is checked is what the macro says.
#define PACKET                                                                                     \
  "struct nd { const unsigned char* snapend; }; extern void use(int);\n"                           \
  "#define TTEST(var,l) ((unsigned long)nd->snapend - (l) <= (unsigned long)nd->snapend && \\\n"   \
  "  (unsigned long)&(var) <= (unsigned long)nd->snapend - (l))\n"                                 \
  "#define TCHECK(var) if (!TTEST(var, sizeof(var))) goto trunc\n"                                 \
  "struct gen { unsigned char np, flags, len[2]; };\n"                                             \
  "struct ke { struct gen h; unsigned short group, pad; };\n"

KAGAMI_REVIEW_CASES(
    T96Checked,
    // The check covers the generic header; the fields after it are read too.
    Case{"larger_record_read", "c", OVER, true,
         PACKET "void f(struct nd* nd, const struct gen* ext){ const struct ke* k;\n"
                "  k=(const struct ke*)ext; TCHECK(*ext); use(k->group); trunc: return; }"},
    Case{"larger_record_checked", "c", OVER, false,
         PACKET "void f(struct nd* nd, const struct gen* ext){ const struct ke* k;\n"
                "  k=(const struct ke*)ext; TCHECK(*k); use(k->group); trunc: return; }"},
    Case{"copied_past_check", "c", OVER, true,
         PACKET "extern void* memcpy(void*, const void*, unsigned long);\n"
                "void f(struct nd* nd, const struct gen* ext){ struct ke k; TCHECK(*ext);\n"
                "  memcpy(&k, ext, sizeof(k)); use(k.group); trunc: return; }"},
    Case{"past_end_pointer", "c", OVER, true,
         "void f(const unsigned char* p, const unsigned char* ep, int* out){\n"
         "  if (ep - p < 4) return; out[0]=p[3]; out[1]=p[4]; }"},
    Case{"within_end_pointer", "c", OVER, false,
         "void f(const unsigned char* p, const unsigned char* ep, int* out){\n"
         "  if (ep - p < 5) return; out[0]=p[3]; out[1]=p[4]; }"},
    Case{"after_the_step", "c", OVER, true,
         "void f(const unsigned char* p, const unsigned char* ep, int* out){\n"
         "  if (p + 2 > ep) return; out[0]=*p++; out[1]=*p++; out[2]=*p; }"},
    Case{"checked_again_after_step", "c", OVER, false,
         "void f(const unsigned char* p, const unsigned char* ep, int* out){\n"
         "  if (p + 2 > ep) return; out[0]=*p++; out[1]=*p++;\n"
         "  if (p >= ep) return; out[2]=*p; }"},
    Case{"past_length", "c", OVER, true,
         "void f(const unsigned char* p, unsigned length, int* out){\n"
         "  if (length < 4) return; out[0]=p[5]; }"},
    Case{"length_copied", "c", OVER, true,
         "void f(const unsigned char* p, unsigned length, int* out){ unsigned left=length-2;\n"
         "  if (left < 4) return; out[0]=p[6]; }"},
    // One element of two bytes is there, not one byte.
    Case{"whole_element", "c", OVER, false,
         "struct E { int a, b; }; void f(const struct E* p, const struct E* end, int* out){\n"
         "  if (p + 1 < end) out[0]=(p+1)->b; }"},
    Case{"elements_left", "c", OVER, false,
         "void f(const unsigned short* p, const unsigned short* end, int* out){\n"
         "  if (end - p < 4) return; out[0]=p[3]; }"},
    Case{
        "captured_length", "c", OVER, false,
        "void f(const unsigned char* p, const unsigned char* snapend, unsigned length, int* out){\n"
        "  int caplen; if (length < 4) return; p+=4; caplen=snapend-p;\n"
        "  if (caplen >= 1) out[0]=p[0]; }"},
    Case{"count_of_elements", "c", OVER, false,
         "void f(const unsigned char* raw, unsigned value_count, int* out){\n"
         "  if (value_count == 2) out[0]=((const unsigned short*)raw)[1]; }"},
    Case{"opaque_context", "c", OVER, false,
         "struct C { char pad[32]; int id; };\n"
         "void f(void* arg, int size, int* out){ struct C* c=arg; if (size != 16) return;\n"
         "  out[0]=c->id; }"},
    Case{"length_counts_down", "c", OVER, false,
         "void f(const unsigned char* p, unsigned length, int* out){\n"
         "  while (length >= 2) { out[0]=p[0]; out[1]=p[1]; p+=2; length-=2; } }"},
    Case{"length_checked_after_step", "c", OVER, false,
         "void f(const unsigned char* p, unsigned length, int* out){\n"
         "  if (length < 2) return; p+=2; length-=2; if (length < 4) return; out[0]=p[3]; }"},
    // An extent that is not known here may cover anything.
    Case{"variable_extent", "c", OVER, false,
         "void f(const unsigned char* p, const unsigned char* ep, unsigned n, int* out){\n"
         "  if (ep - p < 2) return; if (ep - p < n) return; out[0]=p[5]; }"},
    Case{"checked_by_a_call", "c", OVER, false,
         "extern int check_room(const unsigned char*, int);\n"
         "void f(const unsigned char* p, const unsigned char* ep, int* out){\n"
         "  if (ep - p < 2) return; if (!check_room(p, 8)) return; out[0]=p[5]; }"},
    // Only the end of a buffer says what follows.
    Case{"one_at_a_time", "c", OVER, false,
         "void f(const char* p, const char* ep, int* out){\n"
         "  while (p < ep) { out[0]=p[0]; out[1]=p[1]; p++; } }"},
    // How much a small function reads is read off its body, whatever its name.
    Case{"helper_reads_past_check", "c", OVER, true,
         "typedef struct { unsigned v; } word;\n"
         "static unsigned load(const void* p){ return ((const word*)p + 1)->v; }\n"
         "void f(const unsigned char* p, const unsigned char* ep, unsigned* out){\n"
         "  if (ep - p < 4) return; out[0]=load(p); }"},
    Case{"helper_reads_what_is_checked", "c", OVER, false,
         "typedef struct { unsigned v; } word;\n"
         "static unsigned load(const void* p){ return ((const word*)p + 1)->v; }\n"
         "void f(const unsigned char* p, const unsigned char* ep, unsigned* out){\n"
         "  if (ep - p < 8) return; out[0]=load(p); }"},
    Case{"name_of_a_helper_says_nothing", "c", OVER, false,
         "extern unsigned get_be32(const unsigned char* p);\n"
         "void f(const unsigned char* p, const unsigned char* ep, unsigned* out){\n"
         "  if (ep - p < 2) return; out[0]=p[0]; out[1]=get_be32(p); }"});

namespace {

// The pairing is of one file, a write of its count in another.
bool reportedInProject(const char* other) {
  TempDir tmp;
  const std::string shared = "struct S { char* s; int len; };\n";
  tmp.write("a.c", shared + "extern void* malloc(unsigned long long);\n"
                            "void make(struct S* s, int n){ s->len=n; s->s=malloc(s->len); }\n"
                            "void end(struct S* s, int i){ if(i>s->len) return; s->s[i]=0; }\n"
                            "int main(void){ return 0; }\n");
  tmp.write("b.c", shared + other);
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  backend::ParallelOptions options;
  options.dir = tmp.root.generic_string();
  options.jobs = 1;
  const auto result = backend::parallelAnalyzeDir(options, registry);
  for (const auto& r : result.results) {
    for (const auto& d : r.defects) {
      if (d.checker.name == "OFF_BY_ONE")
        return true;
    }
  }
  return false;
}

TEST(T96Project, EveryWriteSeen) {
  EXPECT_TRUE(reportedInProject("int twice(int n){ return n+n; }\n"));
}

TEST(T96Project, CountWrittenElsewhere) {
  EXPECT_FALSE(reportedInProject("void grow(struct S* s){ s->len++; }\n"));
}

} // namespace
