// T-90: overruns through library functions and pointers. Every point has a case
// that must be reported and the corrected code, which must stay silent.
#include "review/support.h"

#define LIBC                                                                                       \
  "typedef __SIZE_TYPE__ size_t; typedef __WCHAR_TYPE__ wchar_t;\n"                                \
  "extern void* malloc(size_t); extern void* calloc(size_t, size_t); extern void free(void*);\n"   \
  "extern void* realloc(void*, size_t); extern void* alloca(size_t);\n"                            \
  "extern void* memcpy(void*, const void*, size_t); extern void* memmove(void*, const void*, "     \
  "size_t);\n"                                                                                     \
  "extern void* memset(void*, int, size_t); extern int memcmp(const void*, const void*, "          \
  "size_t);\n"                                                                                     \
  "extern char* strcpy(char*, const char*); extern char* strncpy(char*, const char*, size_t);\n"   \
  "extern char* strcat(char*, const char*); extern char* strncat(char*, const char*, size_t);\n"   \
  "extern size_t strlen(const char*); extern char* strdup(const char*);\n"                         \
  "extern int sprintf(char*, const char*, ...); extern int snprintf(char*, size_t, const char*, "  \
  "...);\n"                                                                                        \
  "extern int printf(const char*, ...); extern int puts(const char*);\n"                           \
  "extern int scanf(const char*, ...); extern int sscanf(const char*, const char*, ...);\n"        \
  "extern char* gets(char*); extern char* fgets(char*, int, void*);\n"                             \
  "extern long read(int, void*, size_t); extern long recv(int, void*, size_t, int);\n"             \
  "extern size_t strlcpy(char*, const char*, size_t); extern char* stpcpy(char*, const char*);\n"  \
  "extern void bcopy(const void*, void*, size_t);\n"                                               \
  "extern wchar_t* wmemset(wchar_t*, wchar_t, size_t);\n"                                          \
  "extern wchar_t* wcscpy(wchar_t*, const wchar_t*);\n"                                            \
  "extern wchar_t* wcsncpy(wchar_t*, const wchar_t*, size_t);\n"                                   \
  "extern wchar_t* wcscat(wchar_t*, const wchar_t*); extern size_t wcslen(const wchar_t*);\n"      \
  "extern void use(const void*); extern void fill(void*);\n"

#define FWD "FORWARD_BUFFER_OVERFLOW"
#define BWD "BACKWARD_BUFFER_OVERFLOW"
#define OBO "OFF_BY_ONE"
#define SIZE "BUFFER_SIZE_MISMATCH"
#define NUL "MISSING_NUL_TERMINATION"
#define MISUSE "STR_FUNC_MISUSE"
#define ALLOC "ALLOC_SIZE_MISMATCH"
#define ANY FWD "|" BWD "|" OBO "|" SIZE "|" NUL "|" MISUSE "|" ALLOC

// --- kinds of memory ----------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T90Memory,
    Case{"heap_index", "c", FWD, true,
         LIBC "void f(void){ int*p=malloc(10*sizeof(int)); if(!p) return; p[10]=0; free(p); }"},
    Case{"heap_index_ok", "c", ANY, false,
         LIBC "void f(void){ int*p=malloc(10*sizeof(int)); if(!p) return; p[9]=0; free(p); }"},
    Case{"heap_bytes_for_ints", "c", FWD, true,
         LIBC "void f(void){ int*p=alloca(10); for(int i=0;i<10;i++) p[i]=0; use(p); }"},
    Case{"heap_loop_ok", "c", ANY, false,
         LIBC
         "void f(void){ int*p=alloca(10*sizeof(int)); for(int i=0;i<10;i++) p[i]=0; use(p); }"},
    Case{"calloc_deref", "c", FWD, true,
         LIBC "void f(void){ long long*p=calloc(2,sizeof *p); if(!p) return; *(p+2)=1; free(p); }"},
    Case{"calloc_deref_ok", "c", ANY, false,
         LIBC "void f(void){ long long*p=calloc(2,sizeof *p); if(!p) return; *(p+1)=1; free(p); }"},
    Case{"new_array", "cpp", FWD, true, "void f(){ char*p=new char[10]; p[10]=0; delete[] p; }"},
    Case{"new_array_ok", "cpp", ANY, false, "void f(){ char*p=new char[10]; p[9]=0; delete[] p; }"},
    Case{"vla", "c", FWD, true, LIBC "void f(void){ int n=4; int a[n]; a[n]=0; use(a); }"},
    Case{"vla_unknown", "c", FWD, true,
         LIBC "void f(int n){ char a[n]; memset(a,0,n+1); use(a); }"},
    Case{"vla_ok", "c", ANY, false, LIBC "void f(int n){ char a[n]; memset(a,0,n); use(a); }"},
    Case{"realloc_size", "c", FWD, true,
         LIBC "void f(char*p){ char*q=realloc(p,8); if(q){ q[8]=0; free(q); } }"},
    Case{"strdup_size", "c", FWD, true,
         LIBC "void f(void){ char*p=strdup(\"abc\"); if(!p) return; p[4]=0; free(p); }"},
    Case{"strdup_size_ok", "c", ANY, false,
         LIBC "void f(void){ char*p=strdup(\"abc\"); if(!p) return; p[3]=0; free(p); }"},
    Case{"literal_overread", "c", FWD, true, LIBC "void f(char*d){ memcpy(d,\"abc\",8); use(d); }"},
    Case{"symbolic_size", "c", FWD, true,
         LIBC "void f(int n){ char*p=malloc(n); if(!p) return; p[n+1]=0; free(p); }"},
    Case{"symbolic_room", "c", ANY, false,
         LIBC "void f(int n){ char*p=malloc(n+2); if(!p) return; p[n+1]=0; free(p); }"});

KAGAMI_REVIEW_CASES(
    T90Pointer,
    Case{"middle", "c", FWD, true, LIBC "void f(void){ char a[10]; char*p=a+5; p[5]=0; use(a); }"},
    Case{"middle_ok", "c", ANY, false,
         LIBC "void f(void){ char a[10]; char*p=a+5; p[4]=0; p[-5]=0; use(a); }"},
    Case{"before_start", "c", BWD, true,
         LIBC "void f(void){ char a[10]; char*p=a-8; p[0]=0; use(a); }"},
    Case{"before_heap_copy", "c", BWD, true,
         LIBC "void f(const char*s){ char*p=malloc(100); if(!p) return; char*q=p-8; "
              "memcpy(q,s,100); free(p); }"},
    Case{"before_read", "c", BWD, true, LIBC "void f(char*d){ char a[10]=\"\"; strcpy(d,a-4); }"},
    Case{"one_based", "c", ANY, false,
         LIBC "void f(int n){ int*p=malloc(n*sizeof(int)); if(!p) return; int*q=p-1;\n"
              "for(int i=1;i<=n;i++) q[i]=0; free(p); }"},
    Case{"address_of_element", "c", FWD, true,
         LIBC "void f(int i){ char a[10]; if(i==8){ memset(&a[i],0,4); } use(a); }"},
    Case{"address_of_element_ok", "c", ANY, false,
         LIBC "void f(int i){ char a[10]; if(i==6){ memset(&a[i],0,4); } use(a); }"},
    Case{"increment", "c", FWD, true,
         LIBC "void f(void){ char a[2]; char*p=a; p++; p++; *p=0; use(a); }"},
    Case{"increment_ok", "c", ANY, false,
         LIBC "void f(void){ char a[2]; char*p=a; p++; *p=0; use(a); }"},
    Case{"cast_to_wider", "c", FWD, true,
         LIBC "void f(void){ char a[6]; int*p=(int*)a; p[1]=0; use(a); }"},
    Case{"cast_to_wider_ok", "c", ANY, false,
         LIBC "void f(void){ char a[8]; int*p=(int*)a; p[1]=0; use(a); }"},
    Case{"cast_to_bytes", "c", ANY, false,
         LIBC "void f(void){ int a[4]; char*p=(char*)a; p+=12; memset(p,0,4); use(a); }"},
    Case{"cast_to_bytes_past", "c", FWD, true,
         LIBC "void f(void){ int a[4]; char*p=(char*)a; p+=13; memset(p,0,4); use(a); }"},
    Case{"scalar_object", "c", FWD, true, LIBC "void f(void){ int x=0; memset(&x,0,8); use(&x); }"},
    Case{"scalar_object_ok", "c", ANY, false,
         LIBC "void f(void){ int x=0; memset(&x,0,sizeof x); use(&x); }"},
    Case{"rows_as_one_block", "c", ANY, false,
         LIBC "void f(void){ int m[3][4]; memset(&m[0][0],0,sizeof m); use(m); }"},
    Case{"unknown_pointer", "c", ANY, false,
         LIBC "void f(char*p){ p-=1; p[0]=0; memset(p+2,0,100); }"});

// --- records, unions and the idioms around them --------------------------------

KAGAMI_REVIEW_CASES(
    T90Record,
    Case{"member_array", "c", FWD, true,
         LIBC "struct S{char a[8]; void*p;};\n"
              "void f(const char*s){ struct S x; memcpy(x.a,s,sizeof x); use(&x); }"},
    Case{"member_array_ok", "c", ANY, false,
         LIBC "struct S{char a[8]; void*p;};\n"
              "void f(const char*s){ struct S x; memcpy(x.a,s,sizeof x.a); use(&x); }"},
    Case{"member_of_heap_record", "c", FWD, true,
         LIBC "struct S{char a[8]; int n;};\n"
              "void f(void){ struct S*x=malloc(sizeof *x); if(!x) return; memset(x->a,0,9); "
              "free(x); }"},
    Case{"over_allocated_tail", "c", ANY, false,
         LIBC "struct S{int n; char data[4];};\n"
              "void f(void){ struct S*x=malloc(sizeof *x+60); if(!x) return; "
              "memset(x->data,0,64); free(x); }"},
    Case{"struct_hack", "c", ANY, false,
         LIBC "struct S{int n; char data[1];};\n"
              "void f(int n){ struct S*x=malloc(sizeof *x+n); if(!x) return; "
              "memcpy(x->data,\"abcdefgh\",9); x->data[5]=0; free(x); }"},
    Case{"flexible_member", "c", ANY, false,
         LIBC "struct S{int n; char data[];};\n"
              "void f(void){ struct S*x=malloc(sizeof *x+16); if(!x) return; "
              "memset(x->data,0,16); free(x); }"},
    Case{"header_then_payload", "c", ANY, false,
         LIBC "struct H{int n; int m;};\n"
              "void f(void){ struct H*h=malloc(sizeof *h+32); if(!h) return; char*d=(char*)(h+1); "
              "memset(d,0,32); free(h); }"},
    Case{"union_member", "c", ANY, false,
         LIBC "union U{char raw[4]; long long i[4];};\n"
              "void f(void){ union U u; memset(u.raw,0,sizeof u); use(&u); }"},
    Case{"container_of", "c", ANY, false,
         LIBC
         "struct S{int a; int b;};\n"
         "void f(void){ struct S x; int*pb=&x.b; char*base=(char*)pb-__builtin_offsetof(struct "
         "S,b); memset(base,0,sizeof x); use(&x); }"},
    Case{"field_beyond_block", "c", ALLOC, true,
         LIBC "struct S{long long a, b, c;};\n"
              "void f(void){ struct S*p=malloc(sizeof(p)); if(!p) return; p->c=1; free(p); }"},
    Case{"field_in_block", "c", ANY, false,
         LIBC "struct S{long long a, b, c;};\n"
              "void f(void){ struct S*p=malloc(sizeof(*p)); if(!p) return; p->c=1; free(p); }"},
    Case{"partial_variant", "c", ANY, false,
         LIBC "struct S{int kind; union{int small; long long big[8];} u;};\n"
              "void f(void){ struct S*p=malloc(__builtin_offsetof(struct S,u)+sizeof(int));\n"
              "if(!p) return; p->kind=1; p->u.small=2; free(p); }"},
    Case{"type_too_small", "c", ALLOC, true,
         LIBC "void f(void){ long long*p=malloc(4); if(!p) return; *p=1; free(p); }"});

// --- string lengths -----------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T90Strings,
    Case{"literal_too_long", "c", FWD, true,
         LIBC "void f(void){ char d[4]; strcpy(d,\"abcd\"); use(d); }"},
    Case{"literal_fits", "c", ANY, false,
         LIBC "void f(void){ char d[4]; strcpy(d,\"abc\"); use(d); }"},
    Case{"memset_terminator", "c", FWD, true,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]='\\0'; strcpy(d,s); "
              "use(d); }"},
    Case{"memset_short", "c", ANY, false,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',49); s[49]='\\0'; strcpy(d,s); "
              "use(d); }"},
    Case{"strlen_as_count", "c", FWD, true,
         LIBC "void f(void){ char*s=malloc(100); if(!s) return; memset(s,'A',99); s[99]=0;\n"
              "char d[50]; memcpy(d,s,strlen(s)); use(d); free(s); }"},
    Case{"strlen_bounds_loop", "c", FWD, true,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]=0;\n"
              "for(size_t i=0;i<strlen(s);i++) d[i]=s[i]; use(d); }"},
    Case{"length_across_branch", "c", ANY, true,
         LIBC "void f(int k){ char s[100]; char d[50]; memset(s,'A',99); if(k) use(d); "
              "strcpy(d,s); }"},
    Case{"strlen_after_loop", "c", FWD, true,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]=0; "
              "for(int i=0;i<9;i++) d[i]=(char)strlen(s); d[strlen(s)]=0; use(d); }"},
    Case{"strncpy_limit_above_unknown_source", "c", ANY, false,
         LIBC "void f(void*in){ char p[32]; char d[65]; fgets(p,sizeof p,in); "
              "strncpy(d,p,33); use(d); }"},
    Case{"measured_length_is_no_dead_check", "c", ANY, false,
         LIBC "void f(void){ char d[100]=\"\"; size_t n=strlen(d); if(100-n>1) use(d); "
              "if(strlen(d)==0) use(d); }"},
    Case{"builtin_alloca", "c", FWD, true,
         LIBC "void f(void){ char*d=__builtin_alloca(8); strcpy(d,\"0123456789\"); use(d); }"},
    Case{"builtin_memcpy", "c", FWD, true,
         LIBC "void f(void){ char d[8]; __builtin_memcpy(d,\"0123456789\",11); use(d); }"},
    Case{"strcat_appends", "c", FWD, true,
         LIBC "void f(void){ char d[8]=\"abcd\"; strcat(d,\"efgh\"); use(d); }"},
    Case{"strcat_fits", "c", ANY, false,
         LIBC "void f(void){ char d[9]=\"abcd\"; strcat(d,\"efgh\"); use(d); }"},
    Case{"strncat_certain", "c", FWD, true,
         LIBC "void f(void){ char d[8]=\"abcd\"; char s[16]; memset(s,'B',15); s[15]=0; "
              "strncat(d,s,7); use(d); }"},
    Case{"strncat_bound", "c", SIZE, true,
         LIBC "void f(const char*s){ char d[8]=\"\"; strncat(d,s,sizeof d); use(d); }"},
    Case{"strncat_room", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]=\"\"; strncat(d,s,sizeof d-1); use(d); }"},
    Case{"sprintf_string", "c", FWD, true,
         LIBC "void f(void){ char d[8]; sprintf(d,\"id-%s\",\"abcde\"); use(d); }"},
    Case{"sprintf_fits", "c", ANY, false,
         LIBC "void f(int v){ char d[8]; sprintf(d,\"%.3s=%c\",\"abcde\",v); use(d); }"},
    Case{"snprintf_certain", "c", FWD, true,
         LIBC "void f(void){ char d[8]; char s[16]; memset(s,'C',15); s[15]=0; "
              "snprintf(d,16,\"%s\",s); use(d); }"},
    Case{"snprintf_size", "c", FWD, true,
         LIBC "void f(const char*s){ char d[8]; snprintf(d,16,\"%s\",s); use(d); }"},
    Case{"snprintf_ok", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]; snprintf(d,sizeof d,\"%s\",s); use(d); }"},
    Case{"unknown_length", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]; strcpy(d,s); sprintf(d,\"%s\",s); strcat(d,s); "
              "use(d); }"},
    Case{"checked_length", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]; if(strlen(s)<sizeof d) strcpy(d,s); use(d); }"},
    Case{"rewritten_by_call", "c", ANY, false,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]=0; fill(s); "
              "strcpy(d,s); use(d); }"},
    Case{"rewritten_in_loop", "c", ANY, false,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]=0; "
              "for(int i=0;i<100;i++) s[i%100]=0; strcpy(d,s); use(d); }"},
    Case{"cut_after_fill", "c", ANY, false,
         LIBC "void f(void){ char s[100]; char d[50]; memset(s,'A',99); s[99]=0; s[10]=0; "
              "strcpy(d,s); use(d); }"});

KAGAMI_REVIEW_CASES(
    T90Allocation,
    Case{"no_room_for_nul", "c", ALLOC, true,
         LIBC "void f(const char*s){ char*p=malloc(strlen(s)); if(!p) return; strcpy(p,s); "
              "free(p); }"},
    Case{"room_for_nul", "c", ANY, false,
         LIBC "void f(const char*s){ char*p=malloc(strlen(s)+1); if(!p) return; strcpy(p,s); "
              "free(p); }"},
    Case{"memcpy_no_room", "c", ALLOC, true,
         LIBC "void f(const char*s){ size_t n=strlen(s); char*p=malloc(n); if(!p) return; "
              "memcpy(p,s,n+1); free(p); }"},
    Case{"literal_no_room", "c", ALLOC, true,
         LIBC "void f(void){ char*p=malloc(10); if(!p) return; strcpy(p,\"0123456789\"); free(p); "
              "}"},
    Case{"one_report", "c", FWD, false,
         LIBC "void f(const char*s){ char*p=malloc(strlen(s)); if(!p) return; strcpy(p,s); "
              "free(p); }"},
    Case{"measured_plus_one", "c", ANY, false,
         LIBC "void f(const char*s){ int n=strlen(s); char*p=malloc(n+1); if(!p) return; "
              "memcpy(p,s,n); p[n]=0; free(p); }"});

KAGAMI_REVIEW_CASES(
    T90Terminator,
    Case{"strncpy_fills", "c", NUL, true,
         LIBC "void f(void){ char s[20]; char d[8]; memset(s,'A',19); s[19]=0; strncpy(d,s,8); "
              "puts(d); }"},
    Case{"strncpy_terminated", "c", ANY, false,
         LIBC "void f(void){ char s[20]; char d[8]; memset(s,'A',19); s[19]=0; strncpy(d,s,8); "
              "d[7]=0; puts(d); }"},
    Case{"strncpy_rest_unwritten", "c", NUL, true,
         LIBC "void f(void){ char s[20]; char d[16]; memset(s,'A',19); s[19]=0; strncpy(d,s,8); "
              "printf(\"%s\",d); }"},
    Case{"memset_no_terminator", "c", NUL, true,
         LIBC "void f(void){ char s[8]; char d[64]; memset(s,'A',8); strcpy(d,s); use(d); }"},
    Case{"memset_then_terminator", "c", ANY, false,
         LIBC "void f(void){ char s[8]; char d[64]; memset(s,'A',8); s[7]=0; strcpy(d,s); "
              "use(d); }"},
    Case{"unknown_source", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]; strncpy(d,s,8); puts(d); }"},
    Case{"bounded_print", "c", ANY, false,
         LIBC "void f(void){ char s[8]; memset(s,'A',8); printf(\"%.8s\",s); }"});

// --- sized calls --------------------------------------------------------------

KAGAMI_REVIEW_CASES(
    T90Calls,
    Case{"memcpy_dest", "c", FWD, true,
         LIBC "void f(const void*s){ char d[8]; memcpy(d,s,9); use(d); }"},
    Case{"memcpy_source", "c", FWD, true,
         LIBC "void f(void){ char s[8]=\"\"; char d[16]; memcpy(d,s,16); use(d); }"},
    Case{"memmove_ok", "c", ANY, false,
         LIBC "void f(const void*s){ char d[8]; memmove(d,s,sizeof d); use(d); }"},
    Case{"memcmp_past", "c", FWD, true,
         LIBC "int f(const void*s){ char a[4]=\"abc\"; return memcmp(a,s,8); }"},
    Case{"bcopy_dest", "c", FWD, true,
         LIBC "void f(const void*s){ char d[8]; bcopy(s,d,9); use(d); }"},
    Case{"strncpy_count", "c", FWD, true,
         LIBC "void f(const char*s){ char d[8]; strncpy(d,s,16); use(d); }"},
    Case{"strlcpy_count", "c", FWD, true,
         LIBC "void f(const char*s){ char d[8]; strlcpy(d,s,16); use(d); }"},
    Case{"strlcpy_ok", "c", ANY, false,
         LIBC "void f(const char*s){ char d[8]; strlcpy(d,s,sizeof d); use(d); }"},
    Case{"stpcpy_long", "c", FWD, true,
         LIBC "void f(void){ char d[4]; stpcpy(d,\"abcdef\"); use(d); }"},
    Case{"recv_count", "c", FWD, true, LIBC "void f(int s){ char d[8]; recv(s,d,64,0); use(d); }"},
    Case{"read_rest", "c", FWD, true,
         LIBC "void f(int s){ char d[64]; int used=60; read(s,d+used,8); use(d); }"},
    Case{"read_rest_ok", "c", ANY, false,
         LIBC "void f(int s){ char d[64]; int used=60; read(s,d+used,sizeof d-used); use(d); }"},
    Case{"checked_count", "c", FWD, true,
         LIBC "void f(const void*s,unsigned n){ char d[8]; if(n <= 16) memcpy(d,s,n); use(d); }"},
    Case{"checked_count_ok", "c", ANY, false,
         LIBC "void f(const void*s,unsigned n){ char d[8]; if(n <= 8) memcpy(d,s,n); use(d); }"},
    Case{"unknown_count", "c", ANY, false,
         LIBC "void f(const void*s,unsigned n){ char d[8]; memcpy(d,s,n); use(d); }"},
    Case{"sizeof_pointer", "c", SIZE, true,
         LIBC "void f(const char*s){ char d[64]; memcpy(d,s,sizeof(s)); use(d); }"},
    Case{"sizeof_pointer_of_record", "c", SIZE, true,
         LIBC "struct S{long long a[4];}; void f(struct S*p){ memset(p,0,sizeof(p)); }"},
    Case{"sizeof_pointee", "c", ANY, false,
         LIBC "struct S{long long a[4];}; void f(struct S*p){ memset(p,0,sizeof(*p)); }"},
    Case{"sizeof_of_variable_itself", "c", ANY, false,
         LIBC "void f(const void*b){ const char*p; memcpy(&p,b,sizeof(p)); use(p); }"},
    Case{"gets", "c", MISUSE, true, LIBC "void f(void){ char d[64]; gets(d); use(d); }"},
    Case{"scan_unbounded", "c", MISUSE, true,
         LIBC "void f(void){ int n; char d[64]; scanf(\"%d %s\",&n,d); use(d); }"},
    Case{"scan_width", "c", ANY, false,
         LIBC "void f(void){ char d[64]; scanf(\"%63s\",d); use(d); }"},
    Case{"scan_known_source", "c", ANY, false,
         LIBC "void f(void){ char d[64]; sscanf(\"abc\",\"%s\",d); use(d); }"},
    Case{"fgets_room", "c", ANY, false,
         LIBC "void f(void*s){ char d[8]; fgets(d,sizeof d,s); puts(d); }"});

KAGAMI_REVIEW_CASES(
    T90Wide,
    Case{"wmemset", "c", FWD, true,
         LIBC "void f(void){ wchar_t d[10]; wmemset(d,L'a',11); use(d); }"},
    Case{"wmemset_ok", "c", ANY, false,
         LIBC "void f(void){ wchar_t d[10]; wmemset(d,L'a',10); use(d); }"},
    Case{"wcscpy_literal", "c", FWD, true,
         LIBC "void f(void){ wchar_t d[4]; wcscpy(d,L\"abcd\"); use(d); }"},
    Case{"wcscpy_fits", "c", ANY, false,
         LIBC "void f(void){ wchar_t d[4]; wcscpy(d,L\"abc\"); use(d); }"},
    Case{"wcsncpy_count", "c", FWD, true,
         LIBC "void f(const wchar_t*s){ wchar_t d[10]; wcsncpy(d,s,sizeof d); use(d); }"},
    Case{"wcscat_length", "c", FWD, true,
         LIBC
         "void f(void){ wchar_t s[100]; wchar_t d[50]=L\"\"; wmemset(s,L'C',99); s[99]=L'\\0'; "
         "wcscat(d,s); use(d); }"},
    Case{"wcslen_count", "c", FWD, true,
         LIBC "void f(void){ wchar_t s[100]; wchar_t d[50]; wmemset(s,L'C',99); s[99]=0; "
              "memcpy(d,s,wcslen(s)*sizeof(wchar_t)); use(d); }"},
    Case{"wcslen_count_ok", "c", ANY, false,
         LIBC "void f(void){ wchar_t s[100]; wchar_t d[50]; wmemset(s,L'C',49); s[49]=0; "
              "memcpy(d,s,wcslen(s)*sizeof(wchar_t)); use(d); }"});

// One defect, one report, with the CWE the access shows.
TEST(T90, OneReportWithCwe) {
  const auto defects = analyzeSource(LIBC "void f(void){\n"
                                          "  char*p=malloc(8); if(!p) return;\n"
                                          "  memcpy(p,\"0123456789abcdef\",16);\n"
                                          "  free(p);\n"
                                          "}\n");
  ASSERT_EQ(defects.size(), 1u) << describe(defects);
  EXPECT_EQ(defects[0].checker.name, FWD);
  EXPECT_EQ(defects[0].taxonomy.cwe, (std::vector<int>{787, 122}));
}
