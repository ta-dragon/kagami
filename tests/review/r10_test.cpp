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
