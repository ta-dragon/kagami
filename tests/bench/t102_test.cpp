// T-102: indexes and range checks. Every pattern has the code that must stay
// silent and its defective twin.
#include "review/support.h"

#include "backend/parallel.h"

#define BEFORE "BACKWARD_BUFFER_OVERFLOW"
#define AFTER "FORWARD_BUFFER_OVERFLOW|OFF_BY_ONE"
#define WRAPS "INTEGER_OVERFLOW"

#define LIBC                                                                                       \
  "typedef __SIZE_TYPE__ size_t; typedef struct F FILE;\n"                                         \
  "extern size_t strlen(const char*); extern char* fgets(char*, int, FILE*);\n"                    \
  "extern char* getenv(const char*); extern int puts(const char*);\n"                              \
  "extern char* strchr(const char*, int); extern int strcmp(const char*, const char*);\n"          \
  "extern char* strcat(char*, const char*); extern char* strcpy(char*, const char*);\n"            \
  "extern int snprintf(char*, size_t, const char*, ...);\n"

#define LINE "char b[100]; if(!fgets(b,sizeof b,f)) return;\n"

KAGAMI_REVIEW_CASES(
    T102LastCharacter,
    Case{"line_read", "c", BEFORE, true,
         LIBC "void f(FILE* f){ " LINE "  if(b[strlen(b)-1]=='\\n') b[strlen(b)-1]=0; puts(b); }"},
    Case{"line_read_length_tested", "c", BEFORE, false,
         LIBC "void f(FILE* f){ " LINE
              "  size_t n=strlen(b); if(n>0 && b[n-1]=='\\n') b[n-1]=0; puts(b); }"},
    Case{"line_read_first_tested", "c", BEFORE, false,
         LIBC "void f(FILE* f){ " LINE "  if(!*b) return; if(b[strlen(b)-1]=='\\n') puts(b); }"},
    Case{"line_read_element_tested", "c", BEFORE, false,
         LIBC "void f(FILE* f){ " LINE "  if(b[0]=='\\0') return; b[strlen(b)-1]=0; puts(b); }"},
    Case{"through_a_variable", "c", BEFORE, true,
         LIBC "void f(const char* s){ size_t n=strlen(s); if(s[n-1]=='/') puts(s); }"},
    Case{"variable_returns_on_zero", "c", BEFORE, false,
         LIBC "void f(const char* s){ size_t n=strlen(s); if(n==0) return;\n"
              "  if(s[n-1]=='/') puts(s); }"},
    Case{"environment", "c", BEFORE, true,
         LIBC "void f(void){ char* e=getenv(\"HOME\"); if(!e) return;\n"
              "  if(e[strlen(e)-1]=='/') puts(e); }"},
    Case{"environment_compared", "c", BEFORE, false,
         LIBC "void f(void){ char* e=getenv(\"HOME\"); if(!e || !strcmp(e,\"\")) return;\n"
              "  if(e[strlen(e)-1]=='/') puts(e); }"},
    Case{"prefix_appended", "c", BEFORE, false,
         LIBC "void f(const char* s){ char b[64]; snprintf(b,sizeof b,\"x/%s\",s);\n"
              "  if(b[strlen(b)-1]=='/') puts(b); }"},
    Case{"literal_copied", "c", BEFORE, false,
         LIBC "void f(char* s){ strcpy(s,\"a\"); if(s[strlen(s)-1]=='/') puts(s); }"},
    Case{"character_found", "c", BEFORE, false,
         LIBC "void f(const char* s){ if(!strchr(s,'/')) return;\n"
              "  if(s[strlen(s)-1]=='/') puts(s); }"},
    Case{"check_in_a_macro", "c", BEFORE, false,
         LIBC "#define NEED(x) do { if(!(x)[0]) return; } while(0)\n"
              "void f(const char* s){ NEED(s); if(s[strlen(s)-1]=='/') puts(s); }"});

#define LOAD                                                                                       \
  "typedef __SIZE_TYPE__ size_t; extern int puts(const char*);\n"                                  \
  "static unsigned le16(const unsigned char* p){ return p[0] | (p[1] << 8); }\n"

KAGAMI_REVIEW_CASES(T102DecodedLength,
                    Case{"length_from_data", "c", BEFORE, true,
                         LOAD "int f(const unsigned char* p, const char* name){ size_t n=le16(p);\n"
                              "  size_t m=n; return name[m-1]=='/'; }"},
                    Case{"length_from_data_tested", "c", BEFORE, false,
                         LOAD "int f(const unsigned char* p, const char* name){ size_t n=le16(p);\n"
                              "  size_t m=n; if(m==0) return 0; return name[m-1]=='/'; }"},
                    Case{"length_from_the_caller", "c", BEFORE, false,
                         LOAD "int f(const char* name, size_t n){ return name[n-1]=='/'; }"});

KAGAMI_REVIEW_CASES(
    T102TestedTooLate,
    Case{"start_tested_late", "c", BEFORE, true,
         "int f(const char* p, int s){ while(p[s-1]==' ' && s>0) s--; return s; }"},
    Case{"start_tested_first", "c", BEFORE, false,
         "int f(const char* p, int s){ while(s>0 && p[s-1]==' ') s--; return s; }"},
    Case{"through_a_pointer", "c", BEFORE, true,
         "#define BLANK(c) ((c)==' '||(c)=='\\t')\n"
         "int f(const char* p, int s){ while(BLANK(*(p+s-1)) && s>0) s--; return s; }"},
    Case{"loop_counts_down", "c", BEFORE, false,
         "int f(const char* p, unsigned n){ unsigned s; for(s=n; s>0; s--)\n"
         "  if(p[s-1]==' ' && s>1) break; return s; }"},
    Case{"stricter_test_for_another_use", "c", BEFORE, false,
         "int f(const char* p, int s){ while(p[s-1]==' ' && s>1) s--; return s; }"},
    Case{"sentinel_before_the_buffer", "c", BEFORE, false,
         "void f(void){ char all[10]={0}; char* b=all+1; int i=0; while(b[i-1]==0 && i<3) i++;\n"
         "  (void)b; }"},
    Case{"tested_after_the_read", "c", BEFORE, true,
         "int f(const int* t, int i){ int x=t[i]; if(i<0) return 0; return x; }"},
    Case{"end_tested_late", "c", AFTER, true,
         "int f(const int* a, int n){ int i=0; while(a[i]!=7 && i<n) i++; return i; }"},
    Case{"end_tested_first", "c", AFTER, false,
         "int f(const int* a, int n){ int i=0; while(i<n && a[i]!=7) i++; return i; }"},
    Case{"array_end_tested_late", "c", AFTER, true,
         "extern void use(const char*);\n"
         "void f(void){ char b[8]; int i=0; use(b); while(b[i] && i<8) i++; (void)i; }"},
    Case{"string_read_to_its_end", "c", AFTER, false,
         "int f(const char* s, int max){ int i=0; while(s[i] && i<max) i++; return i; }"},
    Case{"list_read_to_its_end", "c", AFTER, false,
         "int f(char** v, int max){ int i=0; while(v[i] && i<max) i++; return i; }"},
    Case{"index_checked_after_the_table", "c", AFTER, true,
         "extern int table[16];\n"
         "int f(int i){ int x=table[i]; if(i>=16) return -1; return x; }"},
    Case{"index_checked_before_the_table", "c", AFTER, false,
         "extern int table[16];\n"
         "int f(int i){ if(i>=16||i<0) return -1; int x=table[i]; if(i>=8) return -1;\n"
         "  return x; }"});

#define WIRE                                                                                       \
  "typedef __UINT32_TYPE__ uint32_t; typedef __SIZE_TYPE__ size_t;\n"                              \
  "static uint32_t le32(const unsigned char* p){\n"                                                \
  "  return p[0] | (p[1]<<8) | (p[2]<<16) | ((uint32_t)p[3]<<24); }\n"                             \
  "extern void use(const unsigned char*, size_t);\n"

KAGAMI_REVIEW_CASES(
    T102WrappingCheck,
    Case{"sum_wraps", "c", WRAPS, true,
         WIRE "int f(const unsigned char* p, uint32_t len){ uint32_t off=le32(p), n=le32(p+4);\n"
              "  if(off+n>len) return -1; use(p+off,n); return 0; }"},
    Case{"subtraction_form", "c", WRAPS, false,
         WIRE "int f(const unsigned char* p, uint32_t len){ uint32_t off=le32(p), n=le32(p+4);\n"
              "  if(off>len || n>len-off) return -1; use(p+off,n); return 0; }"},
    Case{"limited_first", "c", WRAPS, false,
         WIRE "int f(const unsigned char* p, uint32_t len){ uint32_t off=le32(p), n=le32(p+4);\n"
              "  if(off>len) return -1; if(n>len) return -1; if(off+n>len) return -1;\n"
              "  use(p+off,n); return 0; }"},
    Case{"added_in_a_wider_type", "c", WRAPS, false,
         WIRE "int f(const unsigned char* p, size_t len){ uint32_t off=le32(p), n=le32(p+4);\n"
              "  if((size_t)off+n>len) return -1; use(p+off,n); return 0; }"},
    Case{"from_the_caller", "c", WRAPS, false,
         WIRE "int f(const unsigned char* p, uint32_t off, uint32_t n, uint32_t len){\n"
              "  if(off+n>len) return -1; use(p+off,n); return 0; }"});

KAGAMI_REVIEW_CASES(T102VacuousRange,
                    Case{"index_guard_rejects_nothing", "c", "TAUTOLOGICAL_EXPR", true,
                         "extern int tab[10];\n"
                         "void f(int i){ if(i<0 && i>9) return; tab[i]=1; }"},
                    Case{"index_guard_right", "c", "TAUTOLOGICAL_EXPR|FORWARD_BUFFER_OVERFLOW",
                         false,
                         "extern int tab[10];\n"
                         "void f(int i){ if(i<0 || i>9) return; tab[i]=1; }"});

TEST(T102, VacuousIndexGuardIsABoundsDefect) {
  const auto defects = analyzeSource("extern int tab[10];\n"
                                     "void f(int i){ if(i<0 && i>9) return; tab[i]=1; }");
  EXPECT_TRUE(std::any_of(defects.begin(), defects.end(), [](const analysis::Defect& d) {
    return d.checker.name == "TAUTOLOGICAL_EXPR" &&
           std::find(d.taxonomy.cwe.begin(), d.taxonomy.cwe.end(), 129) != d.taxonomy.cwe.end();
  }));
}

KAGAMI_REVIEW_CASES(
    T102ZeroNotExcluded,
    // An upper limit, or a test in the other branch, lets 0 through.
    Case{"only_upper_limit", "c", BEFORE, true,
         LOAD "int f(const unsigned char* p, const char* t){ size_t n=le16(p);\n"
              "  if(n>16) return 0; return t[n-1]=='/'; }"},
    Case{"both_limits", "c", BEFORE, false,
         LOAD "int f(const unsigned char* p, const char* t){ size_t n=le16(p);\n"
              "  if(n<1||n>16) return 0; return t[n-1]=='/'; }"},
    Case{"else_of_a_conjunction", "c", BEFORE, true,
         LOAD "int f(const unsigned char* p, const char* t){ size_t n=le16(p);\n"
              "  if(n>=9 && p[0]) return 1; else return t[n-1]=='/'; }"},
    Case{"inside_the_check", "c", BEFORE, false,
         LOAD "int f(const unsigned char* p, const char* t){ size_t n=le16(p);\n"
              "  if(n>=9) return t[n-1]=='/'; return 0; }"},
    Case{"one_byte", "c", BEFORE, true,
         "int f(const unsigned char* p, const int* t){ unsigned char n=*p; return t[n-1]; }"},
    Case{"one_byte_tested", "c", BEFORE, false,
         "int f(const unsigned char* p, const int* t){ unsigned char n=*p; if(!n) return 0;\n"
         "  return t[n-1]; }"},
    Case{"length_compared_in_another_branch", "c", BEFORE, true,
         LIBC "void f(int k, const char* s){ if(k){ if(strlen(s)==6) puts(s); }\n"
              "  else if(s[strlen(s)-1]==',') puts(s); }"});

#define SHORT                                                                                      \
  "typedef __SIZE_TYPE__ size_t; typedef unsigned int u32;\n"                                      \
  "static unsigned short le16(const void* v){ const unsigned char* p=v;\n"                         \
  "  unsigned a=p[0]; unsigned b=p[1]; return (b << 8) | a; }\n"

KAGAMI_REVIEW_CASES(
    T102Decoders,
    Case{"through_temporaries", "c", BEFORE, true,
         SHORT "int f(const char* p, const char* t){ size_t n=le16(p); return t[n-1]=='/'; }"},
    // Two 16-bit numbers cannot wrap a 32-bit sum.
    Case{"short_sum", "c", WRAPS, false,
         SHORT "int f(const char* p, u32 len){ u32 a=le16(p), b=le16(p+2);\n"
               "  if(a+b>len) return -1; return 0; }"},
    Case{"to_a_const_callee", "c", BEFORE, true,
         LIBC "extern void note(const char*);\n"
              "void f(const char* s){ note(s); if(s[strlen(s)-1]==',') puts(s); }"},
    Case{"to_a_writing_callee", "c", BEFORE, false,
         LIBC "extern void fill(char*);\n"
              "void f(char* s){ fill(s); if(s[strlen(s)-1]==',') puts(s); }"});

KAGAMI_REVIEW_CASES(
    T102TestKept,
    Case{"result_of_the_test_kept", "c", BEFORE, false,
         "extern int atoi(const char*); extern int tab[64];\n"
         "void f(const char* s){ int n=atoi(s); int ok=(n>0)&&(n<=64); if(ok) tab[n-1]=2; }"},
    Case{"parsed_number_untested", "c", BEFORE, true,
         "extern int atoi(const char*); extern int tab[64];\n"
         "void f(const char* s){ int n=atoi(s); if(n>64) return; tab[n-1]=2; }"});

KAGAMI_REVIEW_CASES(
    T102ByteTables,
    // A list the program wrote itself is not data from outside.
    Case{"from_a_local_table", "c", BEFORE, false,
         "void f(int* t){ const unsigned char list[3]={2,3,5}; for(int i=0;i<3;i++){\n"
         "  unsigned char r=list[i]; t[r-1]=0; } }"});
