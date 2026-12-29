// T-80b: integer, buffer and compare-before-assign checkers on the path engine.
// Each point has a case that must be reported and one that must stay silent.
#include "review/support.h"

#define LIBC                                                                                       \
  "typedef unsigned long long size_t;\n"                                                           \
  "extern void* malloc(size_t); extern void* calloc(size_t, size_t);\n"                            \
  "extern void* realloc(void*, size_t); extern void free(void*);\n"                                \
  "extern void* memcpy(void*, const void*, size_t); extern void* memset(void*, int, size_t);\n"    \
  "extern char* strcpy(char*, const char*); extern char* strncpy(char*, const char*, size_t);\n"   \
  "extern int snprintf(char*, size_t, const char*, ...);\n"                                        \
  "extern char* fgets(char*, int, void*); extern size_t fread(void*, size_t, size_t, void*);\n"    \
  "extern int read(int, void*, size_t);\n"

#define FWD "FORWARD_BUFFER_OVERFLOW"
#define BWD "BACKWARD_BUFFER_OVERFLOW"
#define OBO "OFF_BY_ONE"
#define OVF "INTEGER_OVERFLOW"
#define SHIFT "SHIFT_PROBLEM"
#define TRUNC "TRUNCATED_CONVERSION"
#define CMP "COMPARE_BEFORE_ASSIGN"

KAGAMI_REVIEW_CASES(
    T80bInt,
    Case{"compound", "c", OVF, true, "int f(void){ int a=2000000000; a+=2000000000; return a; }"},
    Case{"compound_fits", "c", OVF, false, "int f(void){ int a=1; a+=2; return a; }"},
    Case{"increment", "c", OVF, true, "int f(void){ int a=2147483647; a++; return a; }"},
    Case{"decrement_fits", "c", OVF, false, "int f(void){ int a=-2147483647; a--; return a; }"},
    Case{"unary_minus", "c", OVF, true, "int f(void){ int a=-2147483647-1; return -a; }"},
    Case{"range_from_condition", "c", OVF, true,
         "int f(int x){ if(x > 2147483600) return x + 100; return 0; }"},
    Case{"unconstrained", "c", OVF, false, "int f(int x){ return x + 1; }"},
    Case{"one_sided_range", "c", OVF, false, "int f(int x){ if(x > 0) return x + 1; return 0; }"},
    Case{"derived_from_type_limit", "c", OVF, false,
         "int f(int x){ if(x < 100) return (x + 5) - 10; return 0; }"},
    Case{"product_of_ranges", "c", OVF, true,
         "int f(int a){ if(a > 0 && a <= 100000) return a * 100000; return 0; }"},
    Case{"long_long_operation", "c", OVF, false,
         "long long f(int a){ if(a > 0 && a <= 100000) return (long long)a * 100000; return 0; }"},
    Case{"int_in_long_long_variables", "c", OVF, false,
         "long long f(void){ long long a=100000; long long b=a*a; return b; }"},
    Case{"char_increment_is_int", "c", OVF, false, "int f(void){ char c=127; c++; return c; }"},
    Case{"shift_amount_from_range", "c", SHIFT, true,
         "int f(int n){ if(n >= 32 && n < 40) return 1 << n; return 0; }"},
    Case{"shift_amount_in_range", "c", SHIFT, false,
         "int f(int n){ if(n >= 0 && n < 32) return 1 << n; return 0; }"},
    Case{"shift_amount_negative", "c", SHIFT, true,
         "int f(int n){ if(n < 0) return 1 << n; return 0; }"},
    Case{"shift_wide_operand", "c", SHIFT, false,
         "long long f(void){ long long x=1; return x << 40; }"},
    Case{"implicit_init", "c", TRUNC, true, "char f(void){ int a=300; char c=a; return c; }"},
    Case{"implicit_return", "c", TRUNC, true, "short f(void){ int a=70000; return a; }"},
    Case{"implicit_range", "c", TRUNC, true,
         "char f(int a){ if(a > 1000){ char c=a; return c; } return 0; }"},
    Case{"implicit_compound", "c", TRUNC, true,
         "int f(void){ signed char c=100; c+=200; return c; }"},
    Case{"implicit_byte_pattern", "c", TRUNC, false, "char f(void){ char c=0xff; return c; }"},
    Case{"implicit_unknown", "c", TRUNC, false, "char f(int a){ char c=a; return c; }"},
    Case{"implicit_unsigned_target", "c", TRUNC, false,
         "int f(void){ int a=300; unsigned char c=a; return c; }"},
    Case{"explicit_fits", "c", TRUNC, false,
         "char f(int a){ if(a >= 0 && a <= 127) return (char)a; return 0; }"},
    Case{"explicit_only_possible", "c", TRUNC, false,
         "char f(int a){ if(a <= 200) return (char)a; return 0; }"},
    Case{"switch_64bit_label_taken", "c", "DIV_BY_ZERO", true,
         "int f(void){ unsigned long long x=0xffffffff00000000ull; int z=0;\n"
         "switch(x){ case 0xffffffff00000000ull: return 1/z; default: return 0; } }"},
    Case{"switch_64bit_label_not_taken", "c", "DIV_BY_ZERO", false,
         "int f(void){ long long x=0; int z=0;\n"
         "switch(x){ case 0x100000000ll: return 1/z; default: return 0; } }"});

KAGAMI_REVIEW_CASES(
    T80bBuffer, Case{"global_last", "c", FWD, false, "int g[4]; void f(void){ g[3]=1; }"},
    Case{"global_past", "c", FWD, true, "int g[4]; void f(void){ g[4]=1; }"},
    Case{"global_before", "c", BWD, true, "int g[4]; void f(void){ g[-1]=1; }"},
    Case{"member_last", "c", FWD "|" BWD, false,
         "struct S{int a[4]; int x;}; void f(struct S*s){ s->a[3]=1; s->a[0]=1; }"},
    Case{"member_past", "c", FWD, true,
         "struct S{int a[4]; int x;}; void f(struct S*s){ s->a[4]=1; }"},
    Case{"member_before", "c", BWD, true,
         "struct S{int x; int a[4];}; void f(struct S s){ s.a[-1]=1; }"},
    Case{"flexible_member", "c", FWD, false,
         "struct S{int n; int a[];}; void f(struct S*s){ s->a[10]=1; }"},
    Case{"trailing_one", "c", FWD, false,
         "struct S{int n; int a[1];}; void f(struct S*s){ s->a[10]=1; }"},
    Case{"second_dimension", "c", FWD, true, "void f(void){ int a[3][4]; a[1][4]=1; }"},
    Case{"one_past_address", "c", FWD, false,
         "int* f(void){ static int a[4]; int* e=a+4; (void)e; return &a[4]; }"},
    Case{"string_literal_past", "c", FWD, true,
         "char f(void){ const char* s=\"abc\"; return s[4]; }"},
    Case{"string_literal_nul", "c", FWD, false,
         "char f(void){ const char* s=\"abc\"; return s[3]; }"},
    Case{"heap_last", "c", FWD, false,
         LIBC "void f(void){ char*p=malloc(4); if(!p) return; p[3]=1; free(p); }"},
    Case{"heap_sizeof_past", "c", FWD, true,
         LIBC "void f(void){ int*p=malloc(sizeof(int)*4); if(!p) return; p[4]=1; free(p); }"},
    Case{"heap_sizeof_last", "c", FWD, false,
         LIBC "void f(void){ int*p=malloc(sizeof(int)*4); if(!p) return; p[3]=1; free(p); }"},
    Case{"heap_before", "c", BWD, true,
         LIBC "void f(void){ char*p=malloc(4); if(!p) return; p[-1]=1; free(p); }"},
    Case{"calloc_past", "c", FWD, true,
         LIBC "void f(void){ int*p=calloc(4,sizeof(int)); if(!p) return; p[4]=1; free(p); }"},
    Case{"realloc_grown", "c", FWD, false,
         LIBC "void f(void){ char*p=malloc(4); if(!p) return; char*q=realloc(p,8);\n"
              "if(!q){ free(p); return; } q[7]=1; free(q); }"},
    Case{"realloc_past", "c", FWD, true,
         LIBC "void f(void){ char*p=malloc(4); if(!p) return; char*q=realloc(p,8);\n"
              "if(!q){ free(p); return; } q[8]=1; free(q); }"},
    Case{"new_array_past", "cpp", FWD, true, "void f(){ int* p=new int[4]; p[4]=1; delete[] p; }"},
    Case{"new_array_last", "cpp", FWD, false, "void f(){ int* p=new int[4]; p[3]=1; delete[] p; }"},
    Case{"size_from_range", "c", FWD, true,
         LIBC "void f(int n){ if(n < 1 || n > 4) return; char*p=malloc(n); if(!p) return;\n"
              "p[4]=1; free(p); }"},
    Case{"pointer_arithmetic_past", "c", FWD, true, "void f(void){ int a[4]; int*p=a+2; p[2]=1; }"},
    Case{"pointer_arithmetic_inside", "c", FWD "|" BWD, false,
         "void f(void){ int a[4]; int*p=a+2; p[1]=1; p[-2]=1; }"},
    Case{"pointer_arithmetic_before", "c", BWD, true,
         "void f(void){ int a[4]; int*p=a+2; p[-3]=1; }"},
    Case{"dereference_past", "c", FWD, true, "void f(void){ int a[4]; *(a+4)=1; }"},
    Case{"negative_index", "c", BWD, true, "void f(void){ int a[4]; int i=0; a[i-1]=1; }"},
    Case{"loop_inside", "c", FWD "|" BWD "|" OBO, false,
         "void f(void){ int a[4]; for(int i=0;i<4;i++) a[i]=0; }"},
    Case{"countdown_before", "c", BWD, true,
         "void f(void){ int a[4]; for(int i=3;i>=-1;i--) a[i]=0; }"},
    Case{"countdown_inside", "c", BWD, false,
         "void f(void){ int a[4]; for(int i=3;i>=0;i--) a[i]=0; }"},
    Case{"guard_allows_one_past", "c", FWD, true,
         "void f(int i){ int a[4]; if(i >= 0 && i <= 4) a[i]=1; }"},
    Case{"guard_inside", "c", FWD "|" BWD, false,
         "void f(int i){ int a[4]; if(i >= 0 && i < 4) a[i]=1; }"},
    Case{"upper_guard_only", "c", BWD, false, "void f(int i){ int a[4]; if(i < 4) a[i]=1; }"},
    Case{"unknown_bound", "c", FWD "|" BWD, false,
         "void f(int n){ int a[4]; for(int i=0;i<n;i++) a[i]=0; }"},
    Case{"memcpy_past", "c", FWD, true, LIBC "void f(const char*s){ char d[4]; memcpy(d,s,8); }"},
    Case{"memcpy_fits", "c", FWD, false, LIBC "void f(const char*s){ char d[4]; memcpy(d,s,4); }"},
    Case{"memcpy_source", "c", FWD, true,
         LIBC "void f(void){ char s[4]={0}; char d[8]; memcpy(d,s,8); }"},
    Case{"memset_sizeof", "c", FWD, false, LIBC "void f(void){ int a[4]; memset(a,0,sizeof(a)); }"},
    Case{"memset_count", "c", FWD, true,
         LIBC "void f(void){ int a[4]; memset(a,0,5*sizeof(int)); }"},
    Case{"memset_offset", "c", FWD, true, LIBC "void f(void){ char a[8]; memset(a+4,0,8); }"},
    Case{"strcpy_literal", "c", FWD, true, LIBC "void f(void){ char d[4]; strcpy(d,\"abcd\"); }"},
    Case{"strcpy_literal_fits", "c", FWD, false,
         LIBC "void f(void){ char d[4]; strcpy(d,\"abc\"); }"},
    Case{"strncpy_sizeof", "c", FWD, false,
         LIBC "void f(const char*s){ char d[4]; strncpy(d,s,sizeof(d)); }"},
    Case{"snprintf_too_long", "c", FWD, true,
         LIBC "void f(int v){ char d[8]; snprintf(d,16,\"%d\",v); }"},
    Case{"fgets_too_long", "c", FWD, true, LIBC "void f(void*s){ char d[8]; fgets(d,16,s); }"},
    Case{"fgets_fits", "c", FWD, false, LIBC "void f(void*s){ char d[8]; fgets(d,sizeof(d),s); }"},
    Case{"fread_too_long", "c", FWD, true, LIBC "void f(void*s){ char d[8]; fread(d,4,4,s); }"},
    Case{"read_too_long", "c", FWD, true, LIBC "void f(void){ char d[8]; read(0,d,9); }"},
    Case{"loop_to_size", "c", OBO, true,
         LIBC "void f(int n){ char*p=malloc(n); if(!p) return; for(int i=0;i<=n;i++) p[i]=0;\n"
              "free(p); }"},
    Case{"loop_to_size_is_not_two", "c", FWD, false,
         LIBC "void f(int n){ char*p=malloc(n); if(!p) return; for(int i=0;i<=n;i++) p[i]=0;\n"
              "free(p); }"},
    Case{"loop_to_count_of_sizeof", "c", OBO, true,
         LIBC "void f(int n){ int*p=malloc(n*sizeof(int)); if(!p) return;\n"
              "for(int i=0;i<=n;i++) p[i]=0; free(p); }"},
    Case{"loop_below_size", "c", OBO "|" FWD, false,
         LIBC "void f(int n){ char*p=malloc(n); if(!p) return; for(int i=0;i<n;i++) p[i]=0;\n"
              "free(p); }"},
    Case{"size_is_index", "c", FWD, true,
         LIBC "void f(int n){ char*p=malloc(n); if(!p) return; p[n]=0; free(p); }"},
    Case{"room_for_nul", "c", FWD "|" OBO, false,
         LIBC "void f(int n){ char*p=malloc(n+1); if(!p) return; p[n]=0; free(p); }"},
    Case{"bound_one_too_many", "c", OBO, true,
         "void f(void){ int a[4]; for(int i=0;i<=4;i++) a[i]=0; }"},
    Case{"one_based_loop", "c", OBO, false,
         "void f(void){ int a[4]; for(int i=1;i<=4;i++) a[i-1]=0; }"},
    Case{"guarded_in_body", "c", OBO, false,
         "void f(void){ int a[4]; for(int i=0;i<=4;i++) if(i<4) a[i]=0; }"},
    Case{"terminator_left", "c", OBO, false,
         "void f(const char*s){ char b[8]; int i; for(i=0;i<sizeof(b)-1;i++) b[i]=s[i]; b[i]=0; }"},
    Case{"adjacent_pairs", "c", OBO, false,
         "int f(void){ int a[4]={0}; int n=0; for(int i=0;i<4-1;i++) n+=a[i]<a[i+1]; return n; }"},
    Case{"other_array", "c", OBO, false,
         "void f(void){ int a[4]; int b[8]; a[0]=0; for(int i=0;i<=4;i++) b[i]=0; }"});

KAGAMI_REVIEW_CASES(
    T80bCompare,
    Case{"inner_shadow_uninit", "c", CMP, true,
         "int f(void){ int *p=0; { int *p; if(!p) return 1; } return p!=0; }"},
    Case{"inner_shadow_initialized", "c", CMP, false,
         "int f(void){ int *p; { int *p=0; if(p) return 1; } return 0; }"},
    Case{"assigned_in_condition", "c", CMP, false,
         "extern int* g(void);\nint f(void){ int *p; if((p=g())==0) return 1; return 0; }"},
    Case{"out_parameter", "c", CMP, false,
         "extern void g(int**);\nint f(void){ int *p; g(&p); if(!p) return 1; return 0; }"},
    Case{"after_short_circuit", "c", CMP, true,
         "int f(int n){ int x=0; int *p; if(n > 0) p=&x; if(p != 0) return *p; return 0; }"},
    Case{"loop_condition", "c", CMP, true, "void f(void){ int *p; while(p == 0) break; }"});

// Shapes found on zlib and cJSON.
KAGAMI_REVIEW_CASES(
    T80bEvidence,
    Case{"below_unknown", "c", FWD "|" OVF "|" SHIFT, false,
         "int f(int n,int m){ int a[4]={0}; if(m < n) return a[m] + (1 << m) + (m + 100); "
         "return 0; }"},
    Case{"above_unknown", "c", BWD "|" SHIFT, false,
         "int f(int n,int m){ int a[4]={0}; if(m > n) return a[m] + (1 << m); return 0; }"},
    Case{"unknown_after_loop_test", "c", FWD, false,
         "int f(int n,int*c){ int a[16]={0}; int i; for(i=1;i<n;i++) if(c[i]) break; "
         "return a[i]; }"},
    Case{"postfix_on_member", "c", FWD, false,
         "struct S{unsigned have;}; void f(struct S*s){ int a[4];\n"
         "if(s->have == 3) a[s->have++]=0; }"},
    Case{"postfix_on_member_then_past", "c", FWD, true,
         "struct S{unsigned have;}; void f(struct S*s){ int a[4];\n"
         "if(s->have == 3){ s->have++; a[s->have]=0; } }"},
    Case{"bounded_by_sizeof", "c", FWD, false,
         "extern int more(void);\nvoid f(void){ char b[64]; unsigned long long i;\n"
         "for(i=0;(i < sizeof(b)-1) && more();i++){ switch(more()){ case 1: b[i]=1; break; } } "
         "b[i]=0; }"},
    Case{"offset_and_rest", "c", FWD, false,
         LIBC "void f(const char*s,unsigned n){ char d[8]; if(n <= 8) memcpy(d+n,s,8-n); }"});

KAGAMI_REVIEW_CASES(
    T80bCorrelated,
    Case{"capped_then_subtracted", "c", SHIFT, false,
         "extern int v(void);\nint f(int bits){ int r=0; if(bits < 0 || bits > 16) return 0;\n"
         "do { int put=16-v(); if(put > bits) put=bits; r|=(1 << put)-1; bits-=put; } "
         "while(bits); return r; }"});

// An overflowing operation is reported once, not again as a truncation.
KAGAMI_REVIEW_CASES(T80bOverflowOnly,
                    Case{"overflow_is_not_truncation", "c", TRUNC, false,
                         "int f(int x){ if(x > 100000) return x * 100000; return x; }"});

// sizeof of a complete type is a constant in conditions too.
KAGAMI_REVIEW_CASES(
    T80bSizeof,
    Case{"loop_fills_array", "c", "UNINIT_MEMBER|UNINIT_SCALAR|UNINIT_PTR", false,
         "int f(void){ char l[10]; for(int i=0;i<(int)(sizeof l/sizeof l[0]);i++) l[i]='-';\n"
         "return l[0]; }"},
    Case{"dead_branch", "c", "DIV_BY_ZERO", false,
         "int f(void){ int z=0; if(sizeof(char) != 1) return 1/z; return 0; }"},
    Case{"live_branch", "c", "DIV_BY_ZERO", true,
         "int f(void){ int z=0; if(sizeof(char) == 1) return 1/z; return 0; }"},
    Case{"loop_one_too_far", "c", OBO, true,
         "void f(void){ int a[4]; for(unsigned long long i=0;i<=sizeof a/sizeof a[0];i++) a[i]=0; "
         "}"},
    Case{"index_at_count", "c", OBO "|" FWD, true,
         "void f(void){ int a[4]; a[sizeof a/sizeof a[0]]=0; }"});

// A function with a compile error may lack the statement that changes a value:
// only what constants and declared arrays show is still claimed.
#define GAP "{ unknown_t gap; } "
KAGAMI_REVIEW_CASES(
    T80bIncomplete,
    Case{"overflow_of_variable", "c", OVF, false,
         "int f(void){ int a=2147483647; " GAP "return a+1; }"},
    Case{"shift_of_variable", "c", SHIFT, false, "int f(void){ int n=40; " GAP "return 1<<n; }"},
    Case{"constant_shift", "c", SHIFT, true, "int f(void){ " GAP "return 1<<40; }"},
    Case{"truncation_of_variable", "c", TRUNC, false,
         "char f(void){ int a=300; " GAP "char c=a; return c; }"},
    Case{"index_variable", "c", FWD, false,
         "int f(void){ int a[4]={0}; int i=9; " GAP "return a[i]; }"},
    Case{"constant_index", "c", FWD, true, "int f(void){ int a[4]={0}; " GAP "return a[9]; }"},
    Case{"negative_variable", "c", BWD, false,
         "int f(void){ int a[4]={0}; int i=-1; " GAP "return a[i]; }"},
    Case{"heap_size", "c", FWD, false,
         LIBC "void f(void){ char* p=malloc(4); " GAP "if(p) p[9]=0; free(p); }"},
    Case{"library_length", "c", FWD, false,
         LIBC "void f(void){ char d[4]; int n=9; " GAP "memset(d,0,n); }"},
    Case{"library_constant", "c", FWD, true,
         LIBC "void f(void){ char d[4]; " GAP "memset(d,0,9); }"},
    Case{"deref", "c", FWD, false,
         "int f(void){ int a[4]={0}; int* p=a+9; " GAP "return *p; }"},
    Case{"compare_before_assign", "c", CMP, false,
         "int f(void){ int* p; " GAP "if(p==0) return 1; p=0; return 0; }"},
    Case{"error_elsewhere", "c", OVF, true,
         "void g(void){ " GAP "}\nint f(void){ int a=2147483647; return a+1; }"});
