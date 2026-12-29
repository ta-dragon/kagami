// tests/review/r07_test.cpp — docs/review/0001 R07: integers are not pointers.
// The UNINIT_PTR case of R07 belongs with the move of the UNINIT checkers.
#include "review/support.h"

namespace {

#define ARITH "NULL_ARITH"

KAGAMI_REVIEW_CASES(
    R07,
    Case{"int_counter_is_not_pointer", "c", ARITH, false,
         "int f(int n){ int i, s=0; for(i=0;i<n;i++) s=s+i; return s; }"},
    Case{"int_flag_check", "c", "NULL_ASSIGN_THEN_CHECK|DEAD_ERROR_CHECK", false,
         "extern int cond(void);\n"
         "int f(void){ int rc=0; if(cond()) rc=1; if(rc) return 1; return 0; }"},
    Case{"null_pointer_arith", "c", ARITH, true, "int* f(void){ int *p=0; p++; return p; }"},
    Case{"typedef_integer_counter", "c", ARITH, false,
         "typedef unsigned long size_type;\n"
         "unsigned long f(void){ size_type n=0; n++; n+=2; return n+1; }"},
    Case{"typedef_pointer_increment", "c", ARITH, true,
         "typedef char* str_t; str_t f(void){ str_t p=0; p++; return p; }"},
    Case{"compound_add", "c", ARITH, true, "char* f(int n){ char *p=0; p+=n; return p; }"},
    Case{"plus_zero", "c", ARITH, false, "char* f(void){ char *p=0; return p+0; }"},
    Case{"null_minus_pointer", "c", ARITH, true, "long f(char *e){ char *p=0; return e-p; }"},
    Case{"element_of_null", "c", ARITH, true, "char* f(int i){ char *p=0; return &p[i+1]; }"},
    Case{"reassigned", "c", ARITH, false, "char* f(char *s){ char *p=0; p=s; p++; return p; }"},
    Case{"checked_before", "c", ARITH, false, "char* f(char *p){ if(p) p++; return p; }"},
    Case{"arith_after_failed_check", "c", ARITH, true,
         "char* f(char *p){ if(!p) return p+1; return p; }"},
    Case{"arith_in_conditional", "c", ARITH, false, "char* f(char *p){ return p ? p+1 : 0; }"},
    Case{"arith_in_conjunction", "c", ARITH, false, "int f(char *p){ return p && *(p+1); }"},
    Case{"loop_from_null", "c", ARITH, false,
         "char* f(char **v,int n){ char *p=0; int i; for(i=0;i<n;i++){ p=v[i]; p++; } return p; }"},
    Case{"certain_deref_then_arith_apart", "c", ARITH, true,
         "int* f(int n){ int *p=0; int *r=p+n; return r; }"},
    Case{"reference_to_null", "cpp", ARITH, true,
         "char* f(){ char *p=nullptr; char *&r=p; ++r; return p; }"},
    Case{"method_pointer_member", "cpp", ARITH, false,
         "struct S{ const char* p; const char* g(){ if(!p) return p; return p+1; } };"},
    Case{"array_is_not_null", "c", ARITH, false,
         "int f(void){ int a[4]={0}; int *p=a; return *(p+1); }"});

} // namespace
