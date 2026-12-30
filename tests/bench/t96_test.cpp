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
                         "void f(unsigned x){ char b[4]; unsigned a=x&3;\n"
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
