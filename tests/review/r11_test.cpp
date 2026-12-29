// docs/review/0001 R11 detection tests (T-80a): the cases of the review, then
// a positive and a negative for each rule of what counts as initialised.
#include "review/support.h"

#define SCALAR "UNINIT_SCALAR"
#define MEMBER "UNINIT_MEMBER"
#define PTR "UNINIT_PTR"
#define ANY "UNINIT_SCALAR|UNINIT_MEMBER|UNINIT_PTR"

KAGAMI_REVIEW_CASES(
    R11,
    Case{"out_parameter", "c", SCALAR, false,
         "extern void out(int*);\nint f(void){ int v; out(&v); return v; }"},
    Case{"aggregate_member_write", "c", "UNINIT_SCALAR|UNINIT_MEMBER", false,
         "struct S{int a;int b;};\nint f(void){ struct S s; s.a=1; return s.a; }"},
    Case{"member_through_parameter", "c", MEMBER, false,
         "struct S{int a;int b;};\nint f(struct S *s){ s->b=1; return s->a; }"},
    Case{"static_local_is_zeroed", "c", SCALAR, false,
         "int* f(void){ static int v; return &v; }\nint g(void){ static int v; return v; }"},
    Case{"uninit_one_path", "c", SCALAR, true,
         "extern int cond(void);\nint f(void){ int v; if(cond()) v=1; return v; }"});

KAGAMI_REVIEW_CASES(
    R11Class, Case{"scalar", "c", SCALAR, true, "int f(void){ int v; return v; }"},
    Case{"scalar_is_not_member", "c", "UNINIT_MEMBER|UNINIT_PTR", false,
         "int f(void){ int v; return v; }"},
    Case{"pointer", "c", PTR, true, "int f(void){ int *p; return *p; }"},
    Case{"pointer_is_not_scalar", "c", "UNINIT_SCALAR|UNINIT_MEMBER", false,
         "int f(void){ int *p; return *p; }"},
    Case{"pointer_field", "c", PTR, true,
         "struct S{int *p;};\nint* f(void){ struct S s; return s.p; }"},
    Case{"field", "c", MEMBER, true, "struct S{int a;};\nint f(void){ struct S s; return s.a; }"},
    Case{"field_is_not_scalar", "c", SCALAR, false,
         "struct S{int a;};\nint f(void){ struct S s; return s.a; }"},
    Case{"element", "c", MEMBER, true, "int f(void){ int a[3]; a[0]=1; return a[1]; }"},
    Case{"element_written", "c", ANY, false, "int f(void){ int a[3]; a[1]=1; return a[1]; }"},
    Case{"compound_assign", "c", SCALAR, true, "int f(void){ int v; v+=1; return v; }"},
    Case{"increment_after_write", "c", ANY, false, "int f(void){ int v; v=0; v++; return v; }"});

KAGAMI_REVIEW_CASES(
    R11Tracked, Case{"parameter_pointee", "c", ANY, false, "int f(int *p){ return *p; }"},
    Case{"global", "c", ANY, false, "int g;\nint f(void){ return g; }"},
    Case{"extern_local", "c", ANY, false, "int f(void){ extern int g; return g; }"},
    Case{"malloc", "c", SCALAR, true,
         "#include <stdlib.h>\nint f(void){ int *p=malloc(4); int v; if(!p) return 0; v=*p; "
         "free(p); return v; }"},
    Case{
        "malloc_field", "c", MEMBER, true,
        "#include <stdlib.h>\nstruct S{int a;int b;};\nint f(void){ struct S *s=malloc(sizeof *s); "
        "int v; if(!s) return 0; s->a=1; v=s->b; free(s); return v; }"},
    Case{"malloc_written", "c", ANY, false,
         "#include <stdlib.h>\nint f(void){ int *p=malloc(4); int v; if(!p) return 0; *p=1; v=*p; "
         "free(p); return v; }"},
    Case{"calloc", "c", ANY, false,
         "#include <stdlib.h>\nint f(void){ int *p=calloc(1,4); int v; if(!p) return 0; v=*p; "
         "free(p); return v; }"},
    Case{"realloc_keeps", "c", ANY, false,
         "#include <stdlib.h>\nint f(int *p){ int v; p=realloc(p,8); if(!p) return 0; v=p[0]; "
         "free(p); return v; }"});

KAGAMI_REVIEW_CASES(
    R11Calls,
    Case{"address_to_unknown", "c", ANY, false,
         "extern void init(int*);\nint f(void){ int v; int *p=&v; init(p); return v; }"},
    Case{"array_to_unknown", "c", ANY, false,
         "extern void init(char*);\nint f(void){ char b[8]; init(b); return b[1]; }"},
    Case{"address_in_list", "c", ANY, false,
         "extern void init(int**);\nint f(void){ int a; int b; int *v[2]={&a,&b}; init(v); return "
         "a+b; }"},
    Case{"const_pointer_does_not_write", "c", SCALAR, true,
         "extern void show(const int*);\nint f(void){ int v; show(&v); return v; }"},
    Case{"by_value_reads", "c", SCALAR, true,
         "extern void use(int);\nvoid f(void){ int v; use(v); }"},
    Case{"memset", "c", ANY, false,
         "#include <string.h>\nint f(void){ int a[4]; memset(a,0,sizeof a); return a[2]; }"},
    Case{"memset_struct", "c", ANY, false,
         "#include <string.h>\nstruct S{int a;};\nint f(void){ struct S s; memset(&s,0,sizeof s); "
         "return s.a; }"},
    Case{"memcpy", "c", ANY, false,
         "#include <string.h>\nint f(const char *p){ char b[8]; memcpy(b,p,8); return b[5]; }"},
    Case{"memcpy_source_only", "c", MEMBER, true,
         "#include <string.h>\nint f(char *d){ char b[8]; memcpy(d,b,8); return b[5]; }"},
    Case{"scanf", "c", ANY, false,
         "#include <stdio.h>\nint f(void){ int v; if(scanf(\"%d\",&v)!=1) return 0; return v; }"},
    Case{"fread", "c", ANY, false,
         "#include <stdio.h>\nint f(FILE *h){ char b[8]; fread(b,1,8,h); return b[3]; }"},
    Case{"snprintf", "c", ANY, false,
         "#include <stdio.h>\nint f(int x){ char b[8]; snprintf(b,8,\"%d\",x); return b[1]; }"},
    Case{"own_out_parameter", "c", ANY, false,
         "static void get(int *o){ *o=1; }\nint f(void){ int v; get(&v); return v; }"},
    Case{"va_list", "c", ANY, false,
         "#include <stdarg.h>\nvoid f(int n, ...){ va_list a; va_start(a,n); (void)va_arg(a,int); "
         "va_end(a); }"});

KAGAMI_REVIEW_CASES(
    R11Aggregates,
    Case{"partial_list_zeroes", "c", ANY, false,
         "struct S{int a;int b;};\nint f(void){ struct S s={1}; int a[4]={1}; return s.b+a[3]; }"},
    Case{"copy_is_no_read", "c", ANY, false,
         "struct S{int a;int b;};\nint f(void){ struct S s; struct S t; s.a=1; t=s; return t.a; }"},
    Case{"copy_keeps_holes", "c", MEMBER, true,
         "struct S{int a;int b;};\nint f(void){ struct S s; struct S t; s.a=1; t=s; return t.b; }"},
    Case{"nested_copy_keeps_holes", "c", MEMBER, true,
         "struct I{int a;int b;};struct S{struct I i;};\nint f(void){ struct S s; struct I t; "
         "s.i.a=1; t=s.i; return t.b; }"},
    Case{"union_write", "c", ANY, false,
         "union U{int i;char c;};\nint f(void){ union U u; u.i=1; return u.c; }"},
    Case{"union_unwritten", "c", MEMBER, true,
         "union U{int i;char c;};\nint f(void){ union U u; return u.c; }"},
    Case{"unknown_index", "c", ANY, false, "int f(int i){ int a[4]; a[0]=1; return a[i]; }"},
    Case{"unknown_index_write", "c", ANY, false, "int f(int i){ int a[4]; a[i]=1; return a[0]; }"});

KAGAMI_REVIEW_CASES(
    R11NotReads, Case{"sizeof", "c", ANY, false, "int f(void){ int v; return (int)sizeof(v); }"},
    Case{"void_cast", "c", ANY, false,
         "struct S{int a;};\nvoid f(void){ int v; struct S s; (void)v; (void)s.a; }"},
    Case{"address_of", "c", ANY, false, "int* g;\nvoid f(void){ int v; int a[2]; g=&v; g=&a[1]; }"},
    Case{"address_of_uninit_index", "c", SCALAR, true,
         "int* g;\nvoid f(void){ int i; int a[2]; g=&a[i]; }"});

KAGAMI_REVIEW_CASES(
    R11Paths,
    Case{"both_branches", "c", ANY, false, "int f(int c){ int v; if(c) v=1; else v=2; return v; }"},
    Case{"correlated", "c", ANY, false,
         "extern void use(int);\nvoid f(int c){ int v; if(c) v=1; if(c) use(v); }"},
    Case{"correlated_range", "c", ANY, false,
         "extern void use(int);\nvoid f(int n){ int v; if(n>0) v=1; if(n>0) use(v); }"},
    Case{"anticorrelated", "c", SCALAR, true,
         "extern void use(int);\nvoid f(int c){ int v; if(c) v=1; if(!c) use(v); }"},
    Case{"switch_all", "c", ANY, false,
         "int f(int c){ int v; switch(c){ case 1: v=1; break; default: v=2; } return v; }"},
    Case{"switch_no_default", "c", SCALAR, true,
         "int f(int c){ int v; switch(c){ case 1: v=1; break; case 2: v=2; break; } return v; }"},
    Case{"goto_skips", "c", SCALAR, true,
         "int f(int c){ int v; if(c) goto out; v=1; out: return v; }"},
    Case{"goto_after", "c", ANY, false,
         "int f(int c){ int v; v=0; if(c) goto out; v=1; out: return v; }"},
    Case{"loop_constant_bound", "c", ANY, false,
         "int f(void){ int v; int a[8]; for(int i=0;i<8;i++){ a[i]=i; v=i; } return v+a[2]; }"},
    Case{"loop_may_not_run", "c", SCALAR, true,
         "int f(int n){ int v; for(int i=0;i<n;i++) v=i; return v; }"},
    Case{"loop_first_iteration", "c", SCALAR, true,
         "int f(int n){ int v; int s=0; while(n--){ s+=v; v=n; } return s; }"});

KAGAMI_REVIEW_CASES(
    R11Cxx, Case{"scalar", "cpp", SCALAR, true, "int f(){ int v; return v; }"},
    Case{"pod_field", "cpp", MEMBER, true, "struct S{int a;};\nint f(){ S s; return s.a; }"},
    Case{"pod_value_init", "cpp", ANY, false,
         "struct S{int a;};\nint f(){ S s = S(); S t{}; return s.a+t.a; }"},
    Case{"constructor", "cpp", ANY, false,
         "struct S{S(); int a;};\nint f(){ S s; S arr[2]; return s.a+arr[1].a; }"},
    Case{"default_member_init", "cpp", ANY, false,
         "struct S{int a=0; int b;};\nint f(){ S s; return s.a; }"},
    Case{"non_const_reference", "cpp", ANY, false,
         "void get(int&);\nint f(){ int v; get(v); return v; }"},
    Case{"const_reference_does_not_write", "cpp", SCALAR, true,
         "void show(const int&);\nint f(){ int v; show(v); return v; }"},
    Case{"const_reference_binds", "cpp", ANY, false,
         "void keep(const int&);\nvoid f(){ int v; keep(v); const int& r=v; (void)r; }"},
    Case{"constructor_reference", "cpp", ANY, false,
         "struct F{F(int&);};\nint f(){ int v; F g(v); return v; }"},
    Case{"method_reference", "cpp", ANY, false,
         "struct S{void get(int&);};\nint f(S& s){ int v; s.get(v); return v; }"},
    Case{"dependent_call", "cpp", ANY, false,
         "template<class T> int f(T t){ int v; t.get(v); return v; }"},
    Case{"dependent_type", "cpp", ANY, false, "template<class T> T f(){ T v; return v; }"},
    Case{"stream_input", "cpp", ANY, false,
         "struct In{}; In& operator>>(In&, int&);\nint f(In& in){ int v; in >> v; return v; }"},
    Case{"lambda_writes", "cpp", ANY, false,
         "int f(){ int v; auto set=[&]{ v=1; }; set(); return v; }"},
    Case{"lambda_by_value_reads", "cpp", SCALAR, true,
         "int f(){ int v; auto get=[v]{ return v; }; return get(); }"},
    Case{"decltype_typeid", "cpp", ANY, false,
         "int f(){ int v; decltype(v) w=1; return w + (int)sizeof(v); }"},
    Case{"reference_binds", "cpp", ANY, false, "int f(){ int v; int& r=v; r=1; return v; }"});

// The unknown macro or call that would initialise it is not in the IR.
KAGAMI_REVIEW_CASES(R11Incomplete,
                    Case{"incomplete_unit", "c", ANY, false,
                         "#include \"no_such_header.h\"\n"
                         "int f(void){ int v; v = UNKNOWN(1); return v; }"},
                    Case{"error_in_another_function", "c", SCALAR, true,
                         "void g(void){ return 1; }\nint f(void){ int v; return v; }"},
                    Case{"error_in_this_function", "c", ANY, false,
                         "int f(void){ int v; v = UNKNOWN(1); return v; }"},
                    Case{"complete_unit", "c", SCALAR, true, "int f(void){ int v; return v; }"});
