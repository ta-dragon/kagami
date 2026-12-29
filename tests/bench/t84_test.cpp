// docs/impl/0004 — what the first benchmark runs showed about the frontend.
#include "review/support.h"

#include <chrono>

// C that gcc accepts with a warning (it is common in old projects) must not
// make the function "incomplete", where most checkers stay silent.
TEST(T84, OldCIsAnalyzedCompletely) {
  const char* const functions[] = {
      "void f(int n){ char *p = malloc(4); if (n) { undeclared(n); return; } free(p); }\n",
      "void f(int n){ char *p = malloc(4); int i = p; if (n) return; free(p); }\n",
      "void f(int n){ char *p = malloc(4); int *q = p; if (n) return; free(p); }\n",
      "typedef void (*cb)(int);\nvoid g(char *);\n"
      "void f(int n){ char *p = malloc(4); cb c = g; c(1); if (n) return; free(p); }\n",
      "static n0;\nvoid f(int n){ char *p = malloc(4); if (n) return; free(p); }\n",
      "int f(int n){ char *p = malloc(4); if (n) return; free(p); return 0; }\n",
  };
  for (const char* text : functions) {
    TempDir t;
    t.write("a.c", std::string("#include <stdlib.h>\n") + text);
    const auto r =
        runCli("analyze \"" + t.root.string() + "\" --no-store --out \"" + t.path("r.json") + "\"");
    EXPECT_NE(r.code, 2) << r.out;
    EXPECT_NE(slurp(t.path("r.json")).find("KGM-MEM-001"), std::string::npos) << text << r.out;
  }
}

TEST(T84, RealErrorsStillMakeTheFunctionIncomplete) {
  TempDir t;
  t.write("a.c",
          "#include <stdlib.h>\n"
          "void f(int n){ char *p = malloc(4); if (n) { missing_type x; return; } free(p); }\n");
  runCli("analyze \"" + t.root.string() + "\" --no-store --allow-partial --out \"" +
         t.path("r.json") + "\"");
  EXPECT_EQ(slurp(t.path("r.json")).find("KGM-MEM-001"), std::string::npos);
}

// An attribute in a macro spans from the macro definition to its use. Reading
// that range per function made <windows.h> take ten seconds.
TEST(T84, AttributesInMacrosDoNotRereadTheFile) {
  std::string text = "#define INLINE static __inline__ __attribute__((__always_inline__, "
                     "__nodebug__))\n#define STOP __attribute__((noreturn)) void\n";
  for (int i = 0; i < 4000; ++i)
    text += "INLINE int f" + std::to_string(i) + "(int a, int b) { return a + b; }\n";
  text += "#include <stdlib.h>\nSTOP die(void);\n"
          "void f(int n) { char *p = malloc(4); if (!p) die(); if (n) die(); free(p); }\n";
  TempDir t;
  t.write("a.c", text);
  const auto start = std::chrono::steady_clock::now();
  const auto r = runCli("analyze \"" + t.root.string() + "\" --no-store --style-only --out \"" +
                        t.path("r.json") + "\"");
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(20));
  EXPECT_NE(r.code, 2) << r.out;
}

TEST(T84, ArraysOfIncompleteRecordsDoNotCrash) {
  TempDir t;
  t.write("a.cpp", "struct S;\ntypedef S T;\nextern S e[];\n"
                   "void f() { S v[] = {0, 1}; T w[2]; S *p = v; (void)p; }\n");
  const auto r = runCli("analyze \"" + t.root.string() + "\" --no-store --allow-partial --out \"" +
                        t.path("r.json") + "\"");
  EXPECT_TRUE(r.code == 0 || r.code == 1) << r.code << r.out;
}

// js_strtod of mujs: a union copied over itself made the engine recurse for ever.
TEST(T84, RecordsHoldingTheirOwnCopyDoNotCrash) {
  TempDir t;
  t.write("a.c", "struct N { struct N *next; int v; };\nstruct P { struct N a, b; };\n"
                 "typedef union { double d; unsigned w[2]; } U;\nvoid use(void *);\n"
                 "void f(int n) {\n  struct P p; struct N *q = &p.a; U u, w;\n"
                 "  p.b = p.a; p.a = p.b; p.a.next = q; p.b = *q; *q = p.b;\n"
                 "  while (n--) { u = w; w = u; u = u; p.a = p.a; p.a = *p.a.next; }\n"
                 "  use(&p); use(&u); use(&w);\n}\n");
  const auto r =
      runCli("analyze \"" + t.root.string() + "\" --no-store --out \"" + t.path("r.json") + "\"");
  EXPECT_TRUE(r.code == 0 || r.code == 1) << r.code << r.out;
}
