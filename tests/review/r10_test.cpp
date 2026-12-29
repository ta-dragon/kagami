// docs/review/0001 R10 detection tests (T-79), as written in the review.
#include "review/support.h"

KAGAMI_REVIEW_CASES(
    R10,
    Case{"overwritten_by_call", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern int cond(void);\nint f(void){ int r=0; do { r=cond(); if(r) continue; } while(r); "
         "return r; }"},
    Case{"pointer_reassigned_in_loop", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern int* nx(int*);\nint f(int *h){ int *p=0; while(h){ p=h; h=nx(h); } if(p) return "
         "1; return 0; }"},
    Case{"address_passed", "c", "DEAD_ERROR_CHECK|NULL_ASSIGN_THEN_CHECK", false,
         "extern void out(int*);\nint f(void){ int r=0; out(&r); if(r) return 1; return 0; }"},
    Case{"shadowed_name", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
         "int f(void){ int x=1; int *p=&x; { int *p=0; (void)p; } return *p; }"});

// T-80b: a value that would be a defect is replaced before it is used — by `=`,
// a compound assignment, `++`, an out-parameter, a loop or a `goto`.
#define T80B_CHECKERS                                                                              \
  "FORWARD_BUFFER_OVERFLOW|BACKWARD_BUFFER_OVERFLOW|OFF_BY_ONE|INTEGER_OVERFLOW|SHIFT_PROBLEM|"    \
  "TRUNCATED_CONVERSION|COMPARE_BEFORE_ASSIGN"
#define T80B_USE "a[i]=1; return (1 << i) + (char)i; }"

KAGAMI_REVIEW_CASES(
    R10Ranges,
    Case{"assignment", "c", T80B_CHECKERS, false,
         "int f(void){ int a[4]; int i=2147483647; i=1; " T80B_USE},
    Case{"compound_assignment", "c", T80B_CHECKERS, false,
         "int f(void){ int a[4]; int i=300; i-=299; " T80B_USE},
    Case{"increment", "c", T80B_CHECKERS, false, "int f(void){ int a[4]; int i=-1; i++; " T80B_USE},
    Case{"out_parameter", "c", T80B_CHECKERS, false,
         "extern void g(int*);\nint f(void){ int a[4]; int i=300; g(&i); " T80B_USE},
    Case{"loop", "c", T80B_CHECKERS, false,
         "extern int g(void);\nint f(void){ int a[4]; int i=300; do { i=g(); } "
         "while(g()); " T80B_USE},
    Case{"goto_back", "c", T80B_CHECKERS, false,
         "extern int g(void);\nint f(void){ int a[4]; int i=300; goto set; use: "
         "a[i]=1;\n"
         "return (1 << i) + (char)i; set: i=g(); if(i < 0 || i > 3) return 0; goto use; }"},
    Case{"shadowed_name", "c", T80B_CHECKERS, false,
         "int f(void){ int a[4]; int i=1; { int i=300; (void)i; } " T80B_USE},
    Case{"pointer_replaced", "c", "COMPARE_BEFORE_ASSIGN|FORWARD_BUFFER_OVERFLOW", false,
         "int f(void){ int a[2]; int b[8]; int *p; p=a; p=b; if(p) p[4]=1; return 0; }"});
