// R03: missing CFG edges make reachable code DEAD_CODE.
#include "review/support.h"

KAGAMI_REVIEW_CASES(
    R03,
    Case{"nested_if_in_for", "c", "DEAD_CODE", false,
         "extern int c(void); extern void x(void);\nvoid f(int n){ for(int i=0;i<n;i++){ if(c()) "
         "x(); } x(); }"},
    Case{"nested_block", "c", "DEAD_CODE", false,
         "extern int c(void); extern void x(void);\nvoid f(void){ { if(c()) return; } x(); }"},
    Case{"switch_no_default", "c", "DEAD_CODE", false,
         "int f(int n){ switch(n){ case 1: return 1; } return 0; }"},
    Case{"code_after_return", "c", "DEAD_CODE", true, // 対照
         "extern void x(void);\nint f(void){ return 0; x(); }"},
    // T-73a: noreturn declarations.
    Case{"noreturn_cxx11", "cpp", "DEAD_CODE", true,
         "[[noreturn]] void die(); void x();\nvoid f(){ die(); x(); }"},
    Case{"noreturn_member", "cpp", "DEAD_CODE", true,
         "struct S { [[noreturn]] void die(); }; void x();\nvoid f(S s){ s.die(); x(); }"},
    Case{"noreturn_template", "cpp", "DEAD_CODE", true,
         "template<class T> [[noreturn]] void die(T); void x();\nvoid f(){ die(1); x(); }"},
    Case{"noreturn_c11", "c", "DEAD_CODE", true,
         "_Noreturn void die(void); extern void x(void);\nvoid f(void){ die(); x(); }"},
    Case{"noreturn_stdnoreturn", "c", "DEAD_CODE", true,
         "#include <stdnoreturn.h>\nnoreturn void die(void); extern void x(void);\n"
         "void f(void){ die(); x(); }"},
    Case{"noreturn_gnu", "c", "DEAD_CODE", true,
         "void die(void) __attribute__((noreturn)); extern void x(void);\n"
         "void f(void){ die(); x(); }"},
    Case{"noreturn_declspec", "c", "DEAD_CODE", true,
         "#define NR __declspec(noreturn)\nNR void die(void); extern void x(void);\n"
         "void f(void){ die(); x(); }",
         "-fdeclspec"}, // __declspec is off by default outside Windows targets
    Case{"noreturn_later_redeclaration", "c", "DEAD_CODE", true,
         "void die(void); _Noreturn void die(void); extern void x(void);\n"
         "void f(void){ die(); x(); }"},
    Case{"noreturn_inferred", "c", "DEAD_CODE", true,
         "extern void exit(int); extern void x(void);\nstatic void bail(void){ exit(1); }\n"
         "void f(void){ bail(); x(); }"},
    Case{"noreturn_inferred_two_levels", "c", "DEAD_CODE", true,
         "extern void exit(int); extern void x(void);\nstatic void bail(void);\n"
         "static void die(int n){ if(n) bail(); else exit(2); }\n"
         "static void bail(void){ exit(1); }\nvoid f(void){ die(1); x(); }"},
    Case{"may_return_is_not_inferred", "c", "DEAD_CODE", false,
         "extern void exit(int); extern void x(void);\nstatic void bail(int n){ if(n) exit(1); }\n"
         "void f(void){ bail(0); x(); }"},
    Case{"virtual_throw_is_not_inferred", "cpp", "DEAD_CODE", false,
         "void x(); struct B { virtual void run() { throw 1; } };\n"
         "void f(B& b){ b.run(); x(); }"},
    // T-73a: exceptions.
    Case{"after_try_catch", "cpp", "DEAD_CODE", false,
         "void g(); void x();\nvoid f(){ try { g(); } catch(int) { x(); } x(); }"},
    Case{"handler_of_returning_try", "cpp", "DEAD_CODE", false,
         "int g(); void x();\nint f(){ try { return g(); } catch(...) { x(); } return 0; }"},
    Case{"handler_of_noreturn_call", "cpp", "DEAD_CODE", false,
         "[[noreturn]] void die(); void x();\nvoid f(){ try { die(); } catch(...) { x(); } x(); }"},
    Case{"handler_of_throwing_condition", "cpp", "DEAD_CODE", false,
         "bool c(); void x();\nvoid f(){ try { while(c()) {} return; } catch(...) { x(); } }"},
    Case{"handler_without_visible_throw", "cpp", "DEAD_CODE", false,
         "void x();\nvoid f(int n){ try { n = n + 1; } catch(...) { x(); } }"},
    Case{"unmatched_reaches_outer_try", "cpp", "DEAD_CODE", false,
         "void g(); void x();\n"
         "void f(){ try { try { g(); } catch(int) {} return; } catch(long) { x(); } }"},
    Case{"rethrow_reaches_outer_try", "cpp", "DEAD_CODE", false,
         "void g(); void x();\n"
         "void f(){ try { try { g(); } catch(...) { throw; } } catch(...) { x(); } }"},
    Case{"code_after_throw", "cpp", "DEAD_CODE", true, "void x();\nvoid f(){ throw 1; x(); }"},
    Case{"code_after_rethrow", "cpp", "DEAD_CODE", true,
         "void g(); void x();\nvoid f(){ try { g(); } catch(...) { throw; x(); } }"},
    // T-73a: constant loop conditions, range-for, lambdas.
    Case{"while_one_with_break", "c", "DEAD_CODE", false,
         "extern int c(void); extern void x(void);\n"
         "void f(void){ while(1){ if(c()) break; } x(); }"},
    Case{"while_one_without_break", "c", "DEAD_CODE", true,
         "extern void x(void);\nvoid f(void){ while(1){} x(); }"},
    Case{"while_true_without_break", "cpp", "DEAD_CODE", true,
         "void x();\nvoid f(){ while(true){} x(); }"},
    Case{"for_one_without_break", "c", "DEAD_CODE", true,
         "extern void x(void);\nvoid f(void){ for(;1;){} x(); }"},
    Case{"do_while_zero", "c", "DEAD_CODE", false,
         "extern void x(void);\nvoid f(void){ do { x(); } while(0); x(); }"},
    Case{"while_macro_true_with_break", "c", "DEAD_CODE", false,
         "#include <stdbool.h>\nextern int c(void); extern void x(void);\n"
         "void f(void){ while(true){ if(c()) break; } x(); }"},
    Case{"after_range_for", "cpp", "DEAD_CODE", false,
         "void x(int);\nvoid f(){ int a[2]={0,1}; for(int v : a){ if(v) return; } x(0); }"},
    Case{"noreturn_in_lambda_stays_there", "cpp", "DEAD_CODE", false,
         "extern \"C\" void abort(); void x();\nvoid f(){ auto l = []{ abort(); }; x(); }"},
    Case{"dead_code_in_lambda", "cpp", "DEAD_CODE", true,
         "void x();\nvoid f(){ auto l = []{ return; x(); }; l(); }"});

namespace {
std::set<std::string> reachableLabels(const midend::Cfg& cfg, const std::string& from) {
  std::set<unsigned> seen;
  std::vector<unsigned> work;
  for (const auto& b : cfg.blocks)
    if (b.label == from)
      work.push_back(b.id);
  while (!work.empty()) {
    const unsigned id = work.back();
    work.pop_back();
    if (!seen.insert(id).second)
      continue;
    for (const auto& e : cfg.blocks.at(id).succs)
      work.push_back(e.target);
  }
  std::set<std::string> out;
  for (unsigned id : seen)
    out.insert(cfg.blocks.at(id).label);
  return out;
}
std::unique_ptr<midend::Cfg> cfgOf(ir::TranslationUnit& tu, const char* name) {
  auto* fn = ir::findDecl(tu, name);
  return fn ? midend::buildCfg(fn) : nullptr;
}
} // namespace

TEST(R03, LoopBackEdgeSurvivesNestedIf) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto r = fe.parse(t.write("a.c", "extern int c(void); extern void x(void);\n"
                                   "void f(void){ while(c()){ if(c()) x(); } }\n"));
  auto cfg = cfgOf(r.tu, "f");
  ASSERT_TRUE(cfg);
  EXPECT_TRUE(reachableLabels(*cfg, "after-if").count("while.cond")) << midend::dumpCfgText(*cfg);
}

TEST(R03, BreakInLoopInsideSwitchLeavesTheLoopOnly) {
  TempDir t;
  frontend::ClangFrontend fe;
  auto r = fe.parse(t.write(
      "a.c", "extern int c(void); extern void x(void);\n"
             "void f(int n){ switch(n){ case 1: while(c()){ if(c()) break; } x(); break; } }\n"));
  auto cfg = cfgOf(r.tu, "f");
  ASSERT_TRUE(cfg);
  EXPECT_TRUE(reachableLabels(*cfg, "then").count("after-while")) << midend::dumpCfgText(*cfg);
}
