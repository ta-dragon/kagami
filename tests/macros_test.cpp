// tests/macros_test.cpp — Capture.Macros (T-48).

#include "capture/macros.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace kagami::capture;

namespace {

std::string fixturePath() { return std::string(KAGAMI_P1_FIXTURES_DIR) + "/kgm_037.c"; }

bool hasName(const std::vector<std::string>& names, const std::string& name) {
  for (const std::string& candidate : names) {
    if (candidate == name)
      return true;
  }
  return false;
}

const MacroDefinition* findMacro(const MacroCapture& capture, const std::string& name) {
  for (const MacroDefinition& macro : capture.macros) {
    if (macro.name == name)
      return &macro;
  }
  return nullptr;
}

} // namespace

TEST(CaptureMacros, BranchDiffDetects) {
  const std::string path = fixturePath();
  auto forward = diffMacroBranches(path, {}, {"-DFEATURE_A=1"});
  ASSERT_TRUE(forward.ok) << forward.error;
  EXPECT_TRUE(forward.astChanged);
  EXPECT_NE(forward.baseJson, forward.variantJson);
  EXPECT_TRUE(hasName(forward.baseFunctions, "feature_b"));
  EXPECT_TRUE(hasName(forward.variantFunctions, "feature_a"));
  EXPECT_TRUE(hasName(forward.added, "feature_a"));
  EXPECT_TRUE(hasName(forward.removed, "feature_b"));

  auto reverse = diffMacroBranches(path, {"-DFEATURE_A=1"}, {});
  ASSERT_TRUE(reverse.ok) << reverse.error;
  EXPECT_TRUE(reverse.astChanged);
  EXPECT_TRUE(hasName(reverse.added, "feature_b"));
  EXPECT_TRUE(hasName(reverse.removed, "feature_a"));
}

TEST(CaptureMacros, IdenticalArgsClean) {
  const std::string path = fixturePath();
  for (const std::vector<std::string>& args :
       {std::vector<std::string>{}, std::vector<std::string>{"-DFEATURE_A=1"}}) {
    auto diff = diffMacroBranches(path, args, args);
    ASSERT_TRUE(diff.ok) << diff.error;
    EXPECT_FALSE(diff.astChanged);
    EXPECT_TRUE(diff.added.empty());
    EXPECT_TRUE(diff.removed.empty());
    EXPECT_EQ(diff.baseFunctions, diff.variantFunctions);
    EXPECT_EQ(diff.baseJson, diff.variantJson);
  }
}

TEST(CaptureMacros, BranchDiffDeterministic) {
  const std::string path = fixturePath();
  auto first = diffMacroBranches(path, {}, {"-DFEATURE_A=1"});
  auto second = diffMacroBranches(path, {}, {"-DFEATURE_A=1"});
  ASSERT_TRUE(first.ok) << first.error;
  ASSERT_TRUE(second.ok) << second.error;
  EXPECT_EQ(first.added, second.added);
  EXPECT_EQ(first.removed, second.removed);
  EXPECT_EQ(first.baseFunctions, second.baseFunctions);
  EXPECT_EQ(first.variantFunctions, second.variantFunctions);
  EXPECT_EQ(first.baseJson, second.baseJson);
  EXPECT_EQ(first.variantJson, second.variantJson);
  EXPECT_EQ(first.astChanged, second.astChanged);
}

TEST(CaptureMacros, FunctionLikeMacroCandidate) {
  auto capture = captureMacros(fixturePath());
  ASSERT_TRUE(capture.error.empty()) << capture.error;
  const MacroDefinition* add = findMacro(capture, "ADD");
  ASSERT_TRUE(add) << "ADD macro candidate not recorded";
  EXPECT_TRUE(add->functionLike);
  EXPECT_NE(add->definition.find("x"), std::string::npos);
  EXPECT_EQ(add->file, fixturePath());
  EXPECT_EQ(add->line, 8u);
}

TEST(CaptureMacros, ObjectMacroCandidate) {
  auto capture = captureMacros(fixturePath());
  ASSERT_TRUE(capture.error.empty()) << capture.error;
  const MacroDefinition* object = findMacro(capture, "OBJECT");
  ASSERT_TRUE(object) << "OBJECT macro candidate not recorded";
  EXPECT_FALSE(object->functionLike);
  EXPECT_EQ(object->definition, "7");
  EXPECT_EQ(object->file, fixturePath());
  EXPECT_EQ(object->line, 9u);
}

TEST(CaptureMacros, ActiveDefinesSorted) {
  auto capture = captureMacros(fixturePath(), {"-DOTHER=2", "-DFEATURE_A=1"});
  ASSERT_TRUE(capture.error.empty()) << capture.error;
  ASSERT_EQ(capture.defines.size(), 2u);
  EXPECT_EQ(capture.defines[0], "FEATURE_A=1");
  EXPECT_EQ(capture.defines[1], "OTHER=2");
}

TEST(CaptureMacros, MissingCaptureFile) {
  auto capture = captureMacros(fixturePath() + ".missing");
  EXPECT_NE(capture.error.find("cannot open"), std::string::npos);
  EXPECT_TRUE(capture.macros.empty());
}

TEST(CaptureMacros, MissingBranchInput) {
  auto diff = diffMacroBranches(fixturePath() + ".missing", {}, {});
  EXPECT_FALSE(diff.ok);
  EXPECT_NE(diff.error.find("base parse failed"), std::string::npos);
}
