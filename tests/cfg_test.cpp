#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"

#include <gtest/gtest.h>

#include <cstdio>
#include <fstream>
#include <memory>
#include <string>

using namespace kagami;

namespace {

std::unique_ptr<ir::TranslationUnit> parseSample(const std::string& name) {
  frontend::ClangFrontend fe;
  auto res = fe.parse(std::string(KAGAMI_SAMPLES_DIR) + "/" + name);
  EXPECT_TRUE(res.ok) << res.error;
  auto tu = std::make_unique<ir::TranslationUnit>(std::move(res.tu));
  return tu;
}

bool hasSuccCondPrefix(const midend::Cfg& cfg, const std::string& prefix) {
  for (const auto& b : cfg.blocks) {
    for (const auto& e : b.succs) {
      if (e.cond.rfind(prefix, 0) == 0)
        return true;
    }
  }
  return false;
}

const midend::CfgBlock* findBlock(const midend::Cfg& cfg, const std::string& label) {
  for (const auto& b : cfg.blocks) {
    if (b.label == label)
      return &b;
  }
  return nullptr;
}

} // namespace

TEST(Cfg, AddStraightLine) {
  auto tu = parseSample("c_basic.c");
  auto* add = ir::findDecl(*tu, "add");
  ASSERT_TRUE(add);
  auto cfg = midend::buildCfg(add);
  ASSERT_TRUE(cfg);
  // return-only body: exactly one closed block, no successors.
  ASSERT_EQ(cfg->blocks.size(), 1u);
  EXPECT_TRUE(cfg->blocks[0].closed);
  EXPECT_TRUE(cfg->blocks[0].succs.empty());
}

TEST(Cfg, WhileLoop) {
  auto tu = parseSample("c_basic.c");
  auto* fact = ir::findDecl(*tu, "fact");
  ASSERT_TRUE(fact);
  auto cfg = midend::buildCfg(fact);
  ASSERT_TRUE(cfg);
  EXPECT_GE(cfg->blocks.size(), 3u);
  EXPECT_TRUE(findBlock(*cfg, "while.cond") != nullptr);
  EXPECT_TRUE(findBlock(*cfg, "while.body") != nullptr);

  // A back edge must exist (some edge targeting a block with id <= source).
  bool backEdge = false;
  for (const auto& b : cfg->blocks) {
    for (const auto& e : b.succs) {
      if (e.target <= b.id)
        backEdge = true;
    }
  }
  EXPECT_TRUE(backEdge);
  EXPECT_TRUE(cfg->notes.empty());
}

TEST(Cfg, SwitchDispatch) {
  auto tu = parseSample("c_basic.c");
  auto* classify = ir::findDecl(*tu, "classify");
  ASSERT_TRUE(classify);
  auto cfg = midend::buildCfg(classify);
  ASSERT_TRUE(cfg);
  EXPECT_GE(cfg->blocks.size(), 3u);

  const auto* sw = findBlock(*cfg, "switch");
  ASSERT_TRUE(sw) << "switch block not found";
  // case 0, case 1, case 2, default
  EXPECT_GE(sw->succs.size(), 4u);

  // Fallthrough from case 1 into case 2 must exist.
  bool fallthrough = false;
  for (const auto& b : cfg->blocks) {
    if (b.label == "case") {
      for (const auto& e : b.succs) {
        if (e.cond == "fallthrough")
          fallthrough = true;
      }
    }
  }
  EXPECT_TRUE(fallthrough);
  EXPECT_TRUE(cfg->notes.empty());
}

TEST(Cfg, GotoResolved) {
  auto tu = parseSample("c_basic.c");
  auto* main = ir::findDecl(*tu, "main");
  ASSERT_TRUE(main);
  auto cfg = midend::buildCfg(main);
  ASSERT_TRUE(cfg);
  EXPECT_GE(cfg->blocks.size(), 3u);
  EXPECT_TRUE(hasSuccCondPrefix(*cfg, "goto done")) << "goto edge to 'done' not found";
  EXPECT_TRUE(findBlock(*cfg, "label:done") != nullptr);
  EXPECT_TRUE(cfg->notes.empty());
}

TEST(Cfg, ForLoop) {
  auto tu = parseSample("c_basic.c");
  auto* main = ir::findDecl(*tu, "main");
  ASSERT_TRUE(main);
  auto cfg = midend::buildCfg(main);
  ASSERT_TRUE(cfg);
  EXPECT_TRUE(findBlock(*cfg, "for.cond") != nullptr);
  EXPECT_TRUE(findBlock(*cfg, "for.inc") != nullptr);
  EXPECT_TRUE(findBlock(*cfg, "for.body") != nullptr);
  EXPECT_TRUE(findBlock(*cfg, "after-for") != nullptr);
}

TEST(Cfg, AllFunctionsBuild) {
  // cpp17.cpp and broken.c: every function must build without crashing.
  for (const char* sample : {"cpp17.cpp", "broken.c"}) {
    auto tu = parseSample(sample);
    auto fns = ir::collectFunctions(*tu);
    EXPECT_FALSE(fns.empty()) << sample;
    for (ir::Node* fn : fns) {
      auto cfg = midend::buildCfg(fn);
      ASSERT_TRUE(cfg) << fn->name << " in " << sample;
      EXPECT_FALSE(cfg->blocks.empty()) << fn->name << " in " << sample;
    }
  }
}

TEST(Cfg, DumpText) {
  auto tu = parseSample("c_basic.c");
  auto* fact = ir::findDecl(*tu, "fact");
  auto cfg = midend::buildCfg(fact);
  auto text = midend::dumpCfgText(*cfg);
  EXPECT_NE(text.find("CFG fact"), std::string::npos);
  EXPECT_NE(text.find("while.cond"), std::string::npos);
}
// --- golden CFG shapes (R03) ----------------------------------------------

namespace {

/// "id label[stmt kinds] >target(cond)" per block, "; " separated.
std::string shape(const std::string& source, const std::string& ext = "c") {
  const std::string file = ::testing::TempDir() + "kagami_cfg_" +
                           ::testing::UnitTest::GetInstance()->current_test_info()->name() + "." +
                           ext;
  std::ofstream(file, std::ios::binary) << source;
  frontend::ClangFrontend fe;
  frontend::ParseOptions po;
  if (ext != "c")
    po.clangArgs = {"-std=c++17"};
  auto res = fe.parse(file, po);
  std::remove(file.c_str());
  EXPECT_TRUE(res.ok) << res.error;
  auto* fn = ir::findDecl(res.tu, "f");
  if (!fn)
    return "no f";
  const auto cfg = midend::buildCfg(fn);
  std::string out;
  for (const auto& b : cfg->blocks) {
    out += std::string(out.empty() ? "" : "; ") + std::to_string(b.id) + " " + b.label;
    if (!b.stmts.empty()) {
      out += "[";
      for (size_t i = 0; i < b.stmts.size(); ++i)
        out += std::string(i ? "," : "") + b.stmts[i]->kindName();
      out += "]";
    }
    for (const auto& e : b.succs) {
      out += " >" + std::to_string(e.target);
      if (!e.cond.empty())
        out += "(" + e.cond.substr(0, e.cond.find(" @")) + ")";
    }
  }
  for (const auto& n : cfg->notes)
    out += "; note: " + n;
  return out;
}

std::string forShape(const std::string& header) {
  return shape("extern void x(void);\nvoid f(int i, int n){ for(" + header + ") x(); x(); }\n");
}

} // namespace

// The 8 combinations of present/omitted init, cond and inc (non-compound body).
TEST(CfgGolden, ForInitCondInc) {
  EXPECT_EQ(forShape("i=0; i<n; i++"),
            "0 entry[BinaryOp] >1(<); 1 for.cond >2(<) >4(exit); 2 for.body[CallExpr] >3; "
            "3 for.inc[UnaryOp] >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForInitCond) {
  EXPECT_EQ(forShape("i=0; i<n;"),
            "0 entry[BinaryOp] >1(<); 1 for.cond >2(<) >4(exit); 2 for.body[CallExpr] >3; "
            "3 for.inc >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForInitInc) {
  EXPECT_EQ(forShape("i=0; ; i++"), "0 entry[BinaryOp] >1; 1 for.cond >2; 2 for.body[CallExpr] >3; "
                                    "3 for.inc[UnaryOp] >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForCondInc) {
  EXPECT_EQ(forShape("; i<n; i++"),
            "0 entry >1(<); 1 for.cond >2(<) >4(exit); 2 for.body[CallExpr] >3; "
            "3 for.inc[UnaryOp] >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForInit) {
  EXPECT_EQ(forShape("i=0; ;"), "0 entry[BinaryOp] >1; 1 for.cond >2; 2 for.body[CallExpr] >3; "
                                "3 for.inc >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForCond) {
  EXPECT_EQ(forShape("; i<n;"),
            "0 entry >1(<); 1 for.cond >2(<) >4(exit); 2 for.body[CallExpr] >3; "
            "3 for.inc >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForInc) {
  EXPECT_EQ(forShape("; ; i++"), "0 entry >1; 1 for.cond >2; 2 for.body[CallExpr] >3; "
                                 "3 for.inc[UnaryOp] >1(increment); 4 after-for[CallExpr]");
}
TEST(CfgGolden, ForEmpty) {
  EXPECT_EQ(forShape(";;"), "0 entry >1; 1 for.cond >2; 2 for.body[CallExpr] >3; "
                            "3 for.inc >1(increment); 4 after-for[CallExpr]");
}

TEST(CfgGolden, IfWithInitializer) {
  EXPECT_EQ(shape("int g(); void x();\nvoid f(){ if (int v = g(); v > 0) x(); x(); }\n", "cpp"),
            "0 entry[DeclStmt] >1(>) >2(else); 1 then[CallExpr] >2; 2 after-if[CallExpr]");
  EXPECT_EQ(
      shape("void x(); void y();\nvoid f(int v){ if (v = 1; v > 0) x(); else y(); }\n", "cpp"),
      "0 entry[BinaryOp] >1(>) >2(else); 1 then[CallExpr] >3; 2 else[CallExpr] >3; 3 after-if");
}

TEST(CfgGolden, DoWhile) {
  EXPECT_EQ(shape("extern int c(void); extern void x(void);\n"
                  "void f(void){ do { if(c()) continue; x(); } while(c()); x(); }\n"),
            "0 entry >1; 1 do.body >2(CallExpr) >3(else); 2 then[ContinueStmt] >4(continue); "
            "3 after-if[CallExpr] >4; 4 do.cond >1(CallExpr) >5(exit); 5 after-do[CallExpr]");
}

TEST(CfgGolden, GotoAndLabels) {
  EXPECT_EQ(shape("extern void x(void);\n"
                  "void f(int n){ again: if(n--) goto again; goto out; x(); out: return; }\n"),
            "0 entry >1(fallthrough); 1 label:again >2(--) >3(else); "
            "2 then[GotoStmt] >1(goto again); 3 after-if[GotoStmt] >5(goto out); 4 cont[CallExpr] "
            ">5(fallthrough); 5 label:out[ReturnStmt]");
}

TEST(CfgGolden, SwitchFallthrough) {
  EXPECT_EQ(shape("extern void x(void);\n"
                  "void f(int n){ switch(n){ int u; case 1: case 2: x(); case 3: x(); break; "
                  "default: return; } x(); }\n"),
            "0 entry >1(UnexposedExpr); 1 switch >2(case 1) >3(case 2) >4(case 3) >5(default); "
            "2 case >3(fallthrough); 3 case[CallExpr] >4(fallthrough); 4 case[CallExpr,BreakStmt] "
            ">6(break); "
            "5 default[ReturnStmt]; 6 after-switch[CallExpr]");
}

TEST(CfgGolden, SwitchWithoutDefault) {
  EXPECT_EQ(shape("extern void x(void);\nvoid f(int n){ switch(n){ case 1: x(); } x(); }\n"),
            "0 entry >1(UnexposedExpr); 1 switch >2(case 1) >3(no case); 2 case[CallExpr] "
            ">3(fallthrough); "
            "3 after-switch[CallExpr]");
}

TEST(CfgGolden, NestedBlocks) {
  EXPECT_EQ(shape("extern int c(void); extern void x(void);\n"
                  "void f(void){ { { if(c()) return; } x(); } x(); }\n"),
            "0 entry >1(CallExpr) >2(else); 1 then[ReturnStmt]; 2 after-if[CallExpr,CallExpr]");
}

TEST(CfgGolden, NoReturnCalls) {
  // Declared here: <stdlib.h> has parameters that findDecl would match first.
  const std::string decls = "void exit(int); void abort(void); void _Exit(int);\n"
                            "typedef int jmp_buf[16]; void longjmp(jmp_buf, int);\n"
                            "jmp_buf j; extern void x(void);\n";
  for (const char* call : {"exit(1)", "abort()", "_Exit(1)", "longjmp(j, 1)"}) {
    EXPECT_EQ(shape(decls + "void f(int n){ if(n) { " + call + "; x(); } x(); }\n"),
              "0 entry >1(UnexposedExpr) >3(else); 1 then[CallExpr]; 2 cont[CallExpr] >3; "
              "3 after-if[CallExpr]")
        << call;
  }
  EXPECT_NE(shape(decls + "void f(void){ (abort()); x(); }\n").find("1 cont[CallExpr]"),
            std::string::npos);
}

// --- golden CFG shapes (T-73a) ----------------------------------------------

TEST(CfgGolden, TryCatchSeesStateBeforeThrowingStatement) {
  EXPECT_EQ(shape("void x(); void g();\n"
                  "void f(){ try { x(); g(); } catch(int e) { x(); } catch(...) {} x(); }\n",
                  "cpp"),
            "0 entry >1; 1 try.body >2 >4(exception) >5(exception); "
            "2 try.stmt[CallExpr] >3 >4(exception) >5(exception); 3 try.stmt[CallExpr] >6; "
            "4 catch[Var,CallExpr] >6; 5 catch >6; 6 after-try[CallExpr]");
}

TEST(CfgGolden, NestedTryPropagatesUnmatched) {
  EXPECT_EQ(shape("void x(); void g();\n"
                  "void f(){ try { try { g(); } catch(int) {} } catch(...) { x(); } }\n",
                  "cpp"),
            "0 entry >1; 1 try.body >2; 2 try.body >3 >4(exception) >6(exception); "
            "3 try.stmt[CallExpr] >5; 4 catch[Var] >5; 5 after-try >7; 6 catch[CallExpr] >7; "
            "7 after-try");
}

TEST(CfgGolden, ThrowAndRethrow) {
  EXPECT_EQ(shape("void x();\nvoid f(int n){ if(n) throw 1; x(); }\n", "cpp"),
            "0 entry >1(UnexposedExpr) >2(else); 1 then[ThrowExpr]; 2 after-if[CallExpr]");
  EXPECT_EQ(shape("void g();\nvoid f(){ try { g(); } catch(...) { throw; } }\n", "cpp"),
            "0 entry >1; 1 try.body >2 >3(exception); 2 try.stmt[CallExpr] >4; 3 catch[ThrowExpr]; "
            "4 after-try");
}

TEST(CfgGolden, ForRange) {
  EXPECT_EQ(shape("void x(int);\n"
                  "void f(){ int a[2]={0,1}; for(int v : a){ if(v) break; if(!v) continue; x(v); } "
                  "x(0); }\n",
                  "cpp"),
            "0 entry[DeclStmt,DeclRefExpr] >1; 1 range.cond >2(range) >7(exit); "
            "2 range.body[Var] >3(UnexposedExpr) >4(else); 3 then[BreakStmt] >7(break); "
            "4 after-if >5(!) >6(else); 5 then[ContinueStmt] >1(continue); "
            "6 after-if[CallExpr] >1; 7 after-range[CallExpr]");
}

TEST(CfgGolden, LiteralLoopConditions) {
  EXPECT_EQ(
      shape("void x(void);\nvoid f(void){ while(1){ x(); } }\n"),
      "0 entry >1(IntegerLiteral); 1 while.cond >2(IntegerLiteral); 2 while.body[CallExpr] >1; "
      "3 after-while");
  EXPECT_EQ(shape("void x(void);\nvoid f(void){ for(;1;){ x(); } }\n"),
            "0 entry >1(IntegerLiteral); 1 for.cond >2(IntegerLiteral); 2 for.body[CallExpr] >3; "
            "3 for.inc >1(increment); 4 after-for");
  EXPECT_EQ(shape("void x(void);\nvoid f(void){ do { x(); } while(0); }\n"),
            "0 entry >1; 1 do.body[CallExpr] >2; 2 do.cond >3(exit); 3 after-do");
  EXPECT_EQ(shape("void x();\nvoid f(){ do { x(); } while(true); }\n", "cpp"),
            "0 entry >1; 1 do.body[CallExpr] >2; 2 do.cond >1(BoolLiteral); 3 after-do");
}

TEST(CfgGolden, LambdaBodyIsNotInlined) {
  EXPECT_EQ(shape("void x();\nvoid f(){ auto l = []{ throw 1; }; x(); }\n", "cpp"),
            "0 entry[DeclStmt,CallExpr]");
}
