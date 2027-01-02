// T-108: the order of a check and the use it is for. Every pattern has the
// defective code and its corrected twin, which stays silent.
#include "review/support.h"

#include "backend/parallel.h"

#define OVER "FORWARD_BUFFER_OVERFLOW"
#define BYTES "typedef unsigned char u8; typedef unsigned long u64;\n"

KAGAMI_REVIEW_CASES(
    T108OneByte,
    Case{"end_then_fourth", "c", OVER, true,
         BYTES "int f(const u8* p, const u8* end){ if(p>=end) return 0; return p[3]; }"},
    Case{"end_then_first", "c", OVER, false,
         BYTES "int f(const u8* p, const u8* end){ if(p>=end) return 0; return p[0]; }"},
    Case{"length_then_fourth", "c", OVER, true,
         BYTES "int f(const u8* p, int len){ if(len<1) return 0; return p[3]; }"},
    Case{"length_then_enough", "c", OVER, false,
         BYTES "int f(const u8* p, int len){ if(len<4) return 0; return p[3]; }"},
    Case{"not_zero_then_fourth", "c", OVER, true,
         BYTES "int f(const u8* p, unsigned len){ if(!len) return 0; return p[3]; }"},
    Case{"not_zero_then_first", "c", OVER, false,
         BYTES "int f(const u8* p, unsigned len){ if(!len) return 0; return p[0]; }"},
    // The condition of a loop may stand for the whole stride.
    Case{"stride_of_a_loop", "c", OVER, false,
         BYTES "int f(const u8* p, int size){ const u8* end=p+size; int s=0;\n"
               "  while(p<end){ s+=p[3]; p+=4; } return s; }"});

#define LOAD                                                                                       \
  BYTES "static unsigned be32(const u8* p){ unsigned v=(unsigned)p[0]<<24; v|=p[1]<<16;\n"         \
        "  v|=p[2]<<8; v|=p[3]; return v; }\n"

KAGAMI_REVIEW_CASES(
    T108Loads,
    Case{"load_past_check", "c", OVER, true,
         LOAD "unsigned f(const u8* p, int len){ if(len<2) return 0; return be32(p); }"},
    Case{"load_within_check", "c", OVER, false,
         LOAD "unsigned f(const u8* p, int len){ if(len<4) return 0; return be32(p); }"});

KAGAMI_REVIEW_CASES(
    T108FirstByte,
    Case{"read_then_length", "c", OVER, true,
         BYTES "int f(const u8* in, u64 len){ int zero=*in&7; if(len<1) return -2; return zero; }"},
    Case{"length_then_read", "c", OVER, false,
         BYTES "int f(const u8* in, u64 len){ if(len<1) return -2; return *in&7; }"},
    Case{"read_and_length", "c", OVER, true,
         BYTES "int f(const u8* o, u64 len){ if(o[0]==0 && len>1) return 1; return 0; }"},
    Case{"length_and_read", "c", OVER, false,
         BYTES "int f(const u8* o, u64 len){ if(len>1 && o[0]==0) return 1; return 0; }"},
    // The later test is about more, not about the byte read.
    Case{"type_then_more", "c", OVER, false,
         BYTES "int f(const u8* in, u64 len){ int type=in[0];\n"
               "  if(len>4) return in[4]; return type; }"});

#define CMP BYTES "extern int memcmp(const void*, const void*, u64); extern const u8 id[16];\n"

KAGAMI_REVIEW_CASES(T108Conditions,
                    Case{"compare_in_condition", "c", OVER, true,
                         CMP "int f(const u8* p, const u8* end){ if(end-p<24) return 0;\n"
                             "  if(!memcmp(p,id,16)) return p[72]; return 0; }"},
                    Case{"compare_checked", "c", OVER, false,
                         CMP "int f(const u8* p, const u8* end){ if(end-p<74) return 0;\n"
                             "  if(!memcmp(p,id,16)) return p[72]; return 0; }"});

#define VALUE(test)                                                                                \
  BYTES "u64 f(char* out, const u8* data, u64 size){ u64 length=size, j;\n"                        \
        "  for(j=0; j<100 && length && *data!='>'; j++){ *out++=(char)*data++; length--; }\n"      \
        "  if(" test "*data=='/') out--; *out=0; return j; }"

KAGAMI_REVIEW_CASES(T108CountedScan, Case{"count_ran_out", "c", OVER, true, VALUE("")},
                    Case{"count_looked_at", "c", OVER, false, VALUE("length && ")},
                    Case{"index_ran_out", "c", OVER, true,
                         BYTES
                         "int f(const u8* s, int len){ int i=0; while(i<len && s[i]!=':') i++;\n"
                         "  return s[i]; }"},
                    Case{"index_looked_at", "c", OVER, false,
                         BYTES
                         "int f(const u8* s, int len){ int i=0; while(i<len && s[i]!=':') i++;\n"
                         "  if(i==len) return 0; return s[i]; }"});

KAGAMI_REVIEW_CASES(
    T108ReadThenBound,
    Case{"byte_then_bound", "c", OVER, true,
         BYTES "int f(const u8* p, int n){ const u8* end=p+n; while(*p!='!' && p<end) p++;\n"
               "  return p<end; }"},
    Case{"bound_then_byte", "c", OVER, false,
         BYTES "int f(const u8* p, int n){ const u8* end=p+n; while(p<end && *p!='!') p++;\n"
               "  return p<end; }"},
    Case{"compare_then_bound", "c", OVER, true,
         CMP "int f(const u8* p, int n){ const u8* end=p+n;\n"
             "  while(memcmp(p,id,9) && p<end-9) p++; return p<end; }"},
    Case{"bound_then_compare", "c", OVER, false,
         CMP "int f(const u8* p, int n){ const u8* end=p+n;\n"
             "  while(p<end-9 && memcmp(p,id,9)) p++; return p<end; }"});

#define CTYPE                                                                                      \
  BYTES "extern const unsigned short* tab;\n"                                                      \
        "#define isprint_(c) (tab[(int)(c)] & 4)\n"

KAGAMI_REVIEW_CASES(
    T108ContentScan,
    Case{"printable_run", "c", OVER, true,
         CTYPE "int f(const u8* buf, u64 off, u64 size){ const u8* cp; if(off>=size) return 0;\n"
               "  for(cp=buf+off; *cp && isprint_(*cp); cp++) continue; return (int)(cp-buf); }"},
    Case{"printable_run_bounded", "c", OVER, false,
         CTYPE "int f(const u8* buf, u64 off, u64 size){ const u8* cp; if(off>=size) return 0;\n"
               "  for(cp=buf+off; cp<buf+size && *cp && isprint_(*cp); cp++) continue;\n"
               "  return (int)(cp-buf); }"},
    Case{"skip_zeros", "c", OVER, true,
         "void f(char* cur, char* eos){ if(cur==eos) return; while(!*cur) cur++; }"},
    Case{"skip_zeros_bounded", "c", OVER, false,
         "void f(char* cur, char* eos){ while(cur<eos && !*cur) cur++; }"},
    Case{"until_colon", "c", OVER, true,
         BYTES "int f(const u8* p, const u8* end){ if(p>=end) return 0; while(*p!=':') p++;\n"
               "  return p<end; }"},
    Case{"string_of_char", "c", OVER, false,
         "void f(const char* s, int len){ if(len<1) return; while(*s==' ' || *s=='\\t') s++; }"},
    Case{"no_end_known", "c", OVER, false,
         "int f(const char* s){ const char* p=s; while(*p) p++; return (int)(p-s); }"});

#define COPY BYTES "extern void* memcpy(void*, const void*, u64); struct F { u8 name[16]; };\n"

KAGAMI_REVIEW_CASES(
    T108LengthLimit,
    Case{"length_only_positive", "c", OVER, true,
         COPY "void f(struct F* t, const u8* r, unsigned n){ u8 len; if(n<2) return; len=r[1];\n"
              "  if(len>0) memcpy(t->name, r+2, len); }"},
    Case{"length_only_counted", "c", OVER, true,
         COPY "int f(struct F* t, const u8* r){ int len=r[1], j, s=0; for(j=0;j<len;++j) s+=r[j];\n"
              "  memcpy(t->name, r+2, len); return s; }"},
    Case{"length_limited", "c", OVER, false,
         COPY "void f(struct F* t, const u8* r){ u8 len=r[1]; if(len>16) return;\n"
              "  memcpy(t->name, r+2, len); }"},
    Case{"length_limited_by_size", "c", OVER, false,
         COPY "void f(struct F* t, const u8* r){ u8 len=r[1];\n"
              "  if(len<=sizeof t->name) memcpy(t->name, r+2, len); }"});

#define LAST "BACKWARD_BUFFER_OVERFLOW"
#define STR "extern unsigned long strlen(const char*); extern char* next(void);\n"

KAGAMI_REVIEW_CASES(
    T108EmptyString,
    Case{"empty_literal", "c", LAST, true,
         STR "int f(void){ char s[4]=\"\"; return s[strlen(s)-1]=='\\n'; }"},
    Case{"filled_literal", "c", LAST, false,
         STR "int f(void){ char s[8]=\"abc\"; return s[strlen(s)-1]=='\\n'; }"},
    Case{"found_empty_elsewhere", "c", LAST, true,
         STR "int f(int* v){ char* s=next(); if(*s==0) ++*v;\n"
             "  return s[strlen(s)-1]=='\\n'; }"},
    Case{"empty_refused", "c", LAST, false,
         STR "int f(void){ char* s=next(); if(!*s) return 0; return s[strlen(s)-1]=='\\n'; }"});
