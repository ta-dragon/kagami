#include "frontend/clang_frontend.h"
#include "ir/ir.h"
#include "ir/ir_dump.h"
#include "midend/cfg.h"

#include <gtest/gtest.h>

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