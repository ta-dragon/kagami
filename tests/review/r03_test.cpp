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
         "extern void x(void);\nint f(void){ return 0; x(); }"});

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
