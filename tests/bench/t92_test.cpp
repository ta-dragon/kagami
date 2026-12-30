// T-92 — wrong releases of memory and resources.

#include "review/support.h"

#define INC "#include <stdlib.h>\n#include <stdio.h>\n#include <string.h>\n"
#define POSIX                                                                                      \
  INC "int open(const char*, int, ...); int close(int); long read(int, void*, unsigned long);\n"
#define NOALL "*"

KAGAMI_REVIEW_CASES(
    T92,
    // --- INVALID_FREE -------------------------------------------------------
    Case{"FreeLocalArray", "c", "INVALID_FREE", true, INC "void f(void){ char b[8]; free(b); }\n"},
    Case{"FreeAlias", "c", "INVALID_FREE", true,
         INC "void f(void){ int a[4]; int* p = a; free(p); }\n"},
    Case{"FreeGlobal", "c", "INVALID_FREE", true, INC "char g[8]; void f(void){ free(g); }\n"},
    Case{"FreeAddressOf", "c", "INVALID_FREE", true, INC "void f(void){ int x = 0; free(&x); }\n"},
    Case{"FreeLiteral", "c", "INVALID_FREE", true,
         INC "void f(void){ char* p = \"abc\"; free(p); }\n"},
    Case{"FreeAlloca", "c", "INVALID_FREE", true,
         INC "void f(void){ char* p = __builtin_alloca(8); p[0] = 0; free(p); }\n"},
    Case{"AllocaAlone", "c", NOALL, false,
         INC "void f(void){ char* p = __builtin_alloca(8); p[0] = 0; puts(p); }\n"},
    Case{"DeleteLocal", "cpp", "INVALID_FREE", true,
         "void f(){ int x = 0; int* p = &x; delete p; }\n"},
    Case{"DeleteThis", "cpp", "INVALID_FREE", false, "struct S { void drop(){ delete this; } };\n"},
    Case{"FreeAdvanced", "c", "INVALID_FREE", true,
         INC "void f(void){ char* p = malloc(8); if (!p) return; p++; free(p); }\n"},
    Case{"FreeSum", "c", "INVALID_FREE", true,
         INC "void f(void){ char* p = malloc(8); if (!p) return; free(p + 1); }\n"},
    Case{"FreeMovedInLoop", "c", "INVALID_FREE", true,
         INC "void f(const char* s){ char* p = malloc(100); if (!p) return; strcpy(p, s);\n"
             "  for (; *p != 0; p++) { if (*p == 'S') break; } free(p); }\n"},
    Case{"FreeMovedBack", "c", "INVALID_FREE", false,
         INC
         "void f(void){ char* p = malloc(8); if (!p) return; char* q = p + 4; free(q - 4); }\n"},
    Case{"FreeStart", "c", NOALL, false,
         INC "void f(const char* s){ char* p = malloc(100); if (!p) return; strcpy(p, s);\n"
             "  for (char* q = p; *q != 0; q++) { if (*q == 'S') break; } free(p); }\n"},
    Case{"FreeHeaderOfCallerBlock", "c", "INVALID_FREE", false,
         INC "void f(char* s){ free(s - 8); }\n"},
    Case{"FreeInnerField", "c", "INVALID_FREE", true,
         INC "struct S { int a; int b; }; void f(struct S* s){ free(&s->b); }\n"},
    Case{"FreeFirstField", "c", "INVALID_FREE", false,
         INC "struct S { int a; int b; }; void f(struct S* s){ free(&s->a); }\n"},
    Case{"FreeElementZero", "c", NOALL, false,
         INC "void f(void){ int* p = malloc(8); if (!p) return; free(&p[0]); }\n"},
    Case{"ReallocArray", "c", "INVALID_FREE", true,
         INC "void f(void){ char b[8]; char* p = realloc(b, 16); free(p); }\n"},
    // --- DELETE_MISMATCH -----------------------------------------------------
    Case{"MallocDelete", "cpp", "DELETE_MISMATCH", true,
         "#include <cstdlib>\nvoid f(){ char* p = (char*)malloc(4); delete p; }\n"},
    Case{"NewFree", "cpp", "DELETE_MISMATCH", true,
         "#include <cstdlib>\nvoid f(){ int* p = new int; free(p); }\n"},
    Case{"NewDeleteArray", "cpp", "DELETE_MISMATCH", true,
         "void f(){ int* p = new int; delete[] p; }\n"},
    Case{"NewArrayDelete", "cpp", "DELETE_MISMATCH", true,
         "void f(){ int* p = new int[4]; delete p; }\n"},
    Case{
        "StrdupDelete", "cpp", "DELETE_MISMATCH", true,
        "extern \"C\" char* strdup(const char*); void f(){ char* p = strdup(\"a\"); delete p; }\n"},
    Case{"PopenFclose", "c", "DELETE_MISMATCH", true,
         INC "FILE* popen(const char*, const char*);\n"
             "void f(void){ FILE* p = popen(\"ls\", \"r\"); if (p) fclose(p); }\n"},
    Case{"FopenFree", "c", "DELETE_MISMATCH", true,
         INC "void f(void){ FILE* p = fopen(\"a\", \"r\"); if (p) free(p); }\n"},
    Case{"Matched", "cpp", NOALL, false,
         "#include <cstdlib>\n#include <cstdio>\n"
         "extern \"C\" FILE* popen(const char*, const char*);\nextern \"C\" int pclose(FILE*);\n"
         "void f(){ int* a = new int(1); delete a; int* b = new int[2]; delete[] b;\n"
         "  void* c = malloc(4); free(c); FILE* d = popen(\"x\", \"r\"); if (d) pclose(d); }\n"},
    // --- closing twice, using what is closed ---------------------------------
    Case{"FcloseTwice", "c", "DOUBLE_FREE", true,
         INC
         "void f(void){ FILE* p = fopen(\"a\", \"r\"); if (!p) return; fclose(p); fclose(p); }\n"},
    Case{"FcloseTwiceIsNotUse", "c", "USE_AFTER_FREE", false,
         INC
         "void f(void){ FILE* p = fopen(\"a\", \"r\"); if (!p) return; fclose(p); fclose(p); }\n"},
    Case{"CloseTwice", "c", "DOUBLE_FREE", true,
         POSIX "void f(void){ int d = open(\"a\", 0); if (d < 0) return; close(d); close(d); }\n"},
    Case{"CloseParameterTwice", "c", "DOUBLE_FREE", true,
         POSIX "void f(int d){ close(d); close(d); }\n"},
    Case{"ReadAfterClose", "c", "USE_AFTER_FREE", true,
         POSIX "void f(void){ char b[4]; int d = open(\"a\", 0); if (d < 0) return; close(d);\n"
               "  read(d, b, 4); }\n"},
    Case{"PrintAfterClose", "c", "USE_AFTER_FREE", true,
         INC "void f(void){ FILE* p = fopen(\"a\", \"w\"); if (!p) return; fclose(p); fputs(\"x\", "
             "p); }\n"},
    Case{"PrintFreed", "c", "USE_AFTER_FREE", true,
         INC "void f(void){ char* p = malloc(4); if (!p) return; p[0] = 0; free(p); printf(\"%s\", "
             "p); }\n"},
    Case{"FreedToConstParameter", "c", "USE_AFTER_FREE", true,
         INC
         "void show(const char*); void f(void){ char* p = malloc(4); if (!p) return; p[0] = 0;\n"
         "  free(p); show(p); }\n"},
    Case{"FreedAddressOnly", "c", NOALL, false,
         INC "void forget(const void*); void f(void){ char* p = malloc(4); if (!p) return;\n"
             "  free(p); forget(p); }\n"},
    Case{"WideLeak", "c", "LEAK", true,
         "#include <stdlib.h>\n#include <wchar.h>\nvoid f(void){ wchar_t* p = malloc(40); if (!p) "
         "return;\n"
         "  wcscpy(p, L\"a\"); }\n"},
    Case{"WrongCloseOfStream", "c", "DELETE_MISMATCH", true,
         INC "int close(int); void f(void){ FILE* p = fopen(\"a\", \"r\"); if (p) "
             "close((int)(long)p); }\n"},
    Case{
        "ReopenedDescriptor", "c", NOALL, false,
        POSIX
        "void f(void){ char b[4]; int d = open(\"a\", 0); if (d < 0) return; (void)read(d, b, 4);\n"
        "  close(d); d = open(\"b\", 0); if (d >= 0) close(d); }\n"},
    // --- leaks of resources ----------------------------------------------------
    Case{"DescriptorLeak", "c", "RESOURCE_LEAK", true,
         POSIX
         "void f(void){ char b[4]; int d = open(\"a\", 0); if (d < 0) return; read(d, b, 4); }\n"},
    Case{"UncheckedDescriptorClosed", "c", NOALL, false,
         POSIX "void f(void){ int d = open(\"a\", 0); close(d); }\n"},
    Case{"StandardStreamsStayOpen", "c", NOALL, false,
         POSIX "int dup2(int, int);\nvoid f(void){ int d = open(\"a\", 0); if (d < 0) return;\n"
               "  dup2(d, 0); if (d > 2) close(d); }\n"},
    Case{"SocketLeakOnError", "c", "RESOURCE_LEAK", true,
         POSIX "int socket(int, int, int); int listen(int, int);\n"
               "int f(void){ int s = socket(2, 1, 0); if (s == -1) return -1;\n"
               "  if (listen(s, 5) < 0) return -1; close(s); return 0; }\n"},
    Case{"SocketReturned", "c", NOALL, false,
         POSIX "int socket(int, int, int); int listen(int, int);\n"
               "int f(void){ int s = socket(2, 1, 0); if (s == -1) return -1;\n"
               "  if (listen(s, 5) < 0) { close(s); return -1; } return s; }\n"},
    Case{"FdopenTakesOver", "c", NOALL, false,
         POSIX
         "void f(void){ int d = open(\"a\", 0); if (d < 0) return; FILE* p = fdopen(d, \"r\");\n"
         "  if (!p) { close(d); return; } fclose(p); }\n"},
    Case{"DirectoryLeak", "c", "RESOURCE_LEAK", true,
         "typedef struct D DIR; DIR* opendir(const char*); int closedir(DIR*);\n"
         "void f(void){ DIR* d = opendir(\"a\"); if (!d) return; }\n"},
    Case{"MappingLeak", "c", "RESOURCE_LEAK", true,
         "void* mmap(void*, unsigned long, int, int, int, long);\n"
         "void f(void){ void* p = mmap(0, 64, 1, 2, -1, 0); if (p == (void*)-1) return; }\n"},
    Case{
        "MappingReleased", "c", NOALL, false,
        "void* mmap(void*, unsigned long, int, int, int, long); int munmap(void*, unsigned long);\n"
        "void f(void){ void* p = mmap(0, 64, 1, 2, -1, 0); if (p == (void*)-1) return;\n"
        "  munmap(p, 64); }\n"},
    Case{"OwnFunctionNamedAccept", "cpp", NOALL, false,
         "struct V {}; void accept(V* v, int n);\nvoid f(){ V v; accept(&v, 1); }\n"},
    // --- leaks of memory ---------------------------------------------------------
    Case{"MemberOfFreedOwner", "c", "LEAK", true,
         INC
         "struct S { char* b; }; void f(void){ struct S* s = malloc(sizeof *s); if (!s) return;\n"
         "  s->b = malloc(8); free(s); }\n"},
    Case{"ReallocField", "c", "REALLOC_MISUSE", true,
         INC "struct S { char* b; }; int f(struct S* s){ s->b = realloc(s->b, 64);\n"
             "  if (!s->b) return -1; return 0; }\n"},
    Case{"ReallocLocal", "c", "REALLOC_MISUSE", true,
         INC "int f(void){ char* p = malloc(8); if (!p) return -1; p = realloc(p, 64);\n"
             "  if (!p) return -1; free(p); return 0; }\n"},
    Case{"ReallocLocalOneReport", "c", "LEAK", false,
         INC "int f(void){ char* p = malloc(8); if (!p) return -1; p = realloc(p, 64);\n"
             "  if (!p) return -1; free(p); return 0; }\n"},
    Case{"ReallocUnchecked", "c", "REALLOC_MISUSE", true,
         INC "struct S { char* b; }; void f(struct S* s){ s->b = realloc(s->b, 64); }\n"},
    Case{"ReallocOrDie", "c", NOALL, false,
         INC "struct S { char* b; }; void f(struct S* s){ s->b = realloc(s->b, 64);\n"
             "  if (!s->b) exit(1); }\n"},
    Case{"ReallocViaTemporary", "c", NOALL, false,
         INC "struct S { char* b; }; int f(struct S* s){ char* t = realloc(s->b, 64);\n"
             "  if (!t) return -1; s->b = t; return 0; }\n"},
    Case{"ReallocRestored", "c", "REALLOC_MISUSE", false,
         INC
         "struct S { char* b; }; int f(struct S* s){ char* old = s->b; s->b = realloc(s->b, 64);\n"
         "  if (!s->b) { s->b = old; return -1; } return 0; }\n"},
    Case{"FreedThroughUnion", "c", NOALL, false,
         INC "union U { char* a; char* b; }; void f(void){ union U u; char* p = malloc(4);\n"
             "  if (!p) return; u.a = p; free(u.b); }\n"},
    Case{"UseAfterFreeThroughUnion", "c", "USE_AFTER_FREE", true,
         INC "union U { char* a; char* b; }; void f(void){ union U u; char* p = malloc(4);\n"
             "  if (!p) return; u.a = p; free(p); u.b[0] = 1; }\n"});
