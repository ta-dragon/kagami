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
