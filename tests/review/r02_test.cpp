// docs/review/0001 R02 detection tests (T-79), as written in the review.
#include "review/support.h"

#define FREE_DECL                                                                                  \
  "extern void* malloc(unsigned long long); extern void free(void*); extern int cond(void);\n"
KAGAMI_REVIEW_CASES(R02,
                    // --- 経路ごとの状態:誤検出してはならない ---
                    Case{"free_then_return", "c", "USE_AFTER_FREE|DOUBLE_FREE", false,
                         FREE_DECL "void f(void){ int *p=malloc(4); if(!p) return; if(cond()){ "
                                   "free(p); return; } *p=1; free(p); }"},
                    Case{"exclusive_free", "c", "DOUBLE_FREE", false,
                         FREE_DECL
                         "void f(int n){ void *p=malloc(4); if(n) free(p); else free(p); }"},
                    Case{"short_circuit_guard", "c", "FORWARD_NULL|DEREF_AFTER_NULL", false,
                         "int f(void){ int *p=0; if(p && *p) return 1; return 0; }"},
                    Case{"div_guarded", "c", "DIV_BY_ZERO", false,
                         "int f(int x,int z){ if(z==0) return 0; return x/z; }"},
                    // --- 経路ごとの状態:見逃してはならない ---
                    Case{"null_on_one_path", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
                         FREE_DECL "int f(int *q){ int *p=q; if(cond()) p=0; return *p; }"},
                    Case{"null_branch_deref", "c", "FORWARD_NULL|DEREF_AFTER_NULL", true,
                         "int f(int *p){ if(p==0){ return *p; } return 0; }"},
                    Case{"leak_early_return", "c", "LEAK", true,
                         FREE_DECL "int f(void){ int *p=malloc(4); if(!p) return 1; if(cond()) "
                                   "return 2; free(p); return 0; }"},
                    Case{"leak_one_branch", "c", "LEAK", true,
                         FREE_DECL "void f(int n){ void *p=malloc(4); if(n) free(p); }"},
                    Case{"div_zero_one_path", "c", "DIV_BY_ZERO", true,
                         FREE_DECL "int f(int x){ int z=0; if(cond()) z=1; return x/z; }"},
                    // --- 対照(現状でも正しい。回帰させないこと) ---
                    Case{"control_double_free", "c", "DOUBLE_FREE", true,
                         FREE_DECL "void f(void){ void *p=malloc(4); free(p); free(p); }"});

TEST(R02, InfeasiblePathIsPruned) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto parsed = fe.parse(t.write("a.c", "int f(void){ int x=0; if(x) return 1; return 2; }\n"));
  ASSERT_TRUE(parsed.ok);
  auto* fn = ir::findDecl(parsed.tu, "f");
  ASSERT_TRUE(fn);
  auto cfg = midend::buildCfg(fn);
  analysis::AnalysisBudget budget;
  EXPECT_EQ(engine::executeFunction(*cfg, *fn, budget).paths.size(), 1u);
}
