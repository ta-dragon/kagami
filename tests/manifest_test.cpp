// tests/manifest_test.cpp — Capture.Manifest (T-47).

#include "capture/manifest.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace kagami::capture;

namespace {

std::filesystem::path makeRoot(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

ManifestUnit makeUnit(const std::string& source, const std::string& id) {
  ManifestUnit unit;
  unit.id = id;
  unit.source = source;
  unit.language = "c";
  unit.standard = "c11";
  unit.command = "clang -c " + source + " -o build/a.o";
  unit.output = "build/a.o";
  return unit;
}

} // namespace

TEST(CaptureManifest, RoundTrip) {
  auto root = makeRoot("kagami_manifest_roundtrip");
  Manifest manifest;
  manifest.toolchain.id = "clang";
  manifest.toolchain.version = "19.1.0";
  manifest.toolchain.target = "x86_64-pc-windows-msvc";
  ManifestUnit unit = makeUnit("src/a.c", "tu-0001");
  unit.defines = {"NDEBUG=1"};
  unit.includes = {"include/a.h"};
  unit.isGenerated = true;
  manifest.compilationUnits.push_back(unit);

  const std::string path = (root / "manifest.json").string();
  std::string error;
  ASSERT_TRUE(saveManifest(manifest, path, error)) << error;
  auto loaded = loadManifest(path);
  ASSERT_TRUE(loaded.error.empty()) << loaded.error;
  EXPECT_EQ(loaded.toolchain.id, "clang");
  EXPECT_EQ(loaded.toolchain.version, "19.1.0");
  EXPECT_EQ(loaded.toolchain.target, "x86_64-pc-windows-msvc");
  ASSERT_EQ(loaded.compilationUnits.size(), 1u);
  const ManifestUnit& actual = loaded.compilationUnits[0];
  EXPECT_EQ(actual.id, "tu-0001");
  EXPECT_EQ(actual.source, "src/a.c");
  EXPECT_EQ(actual.language, "c");
  EXPECT_EQ(actual.standard, "c11");
  EXPECT_EQ(actual.command, unit.command);
  EXPECT_EQ(actual.defines, unit.defines);
  EXPECT_EQ(actual.includes, unit.includes);
  EXPECT_EQ(actual.output, unit.output);
  EXPECT_TRUE(actual.isGenerated);
  std::filesystem::remove_all(root);
}

TEST(CaptureManifest, EmptyRoundTrip) {
  auto root = makeRoot("kagami_manifest_empty");
  Manifest empty;
  const std::string path = (root / "manifest.json").string();
  std::string error;
  ASSERT_TRUE(saveManifest(empty, path, error)) << error;
  auto loaded = loadManifest(path);
  ASSERT_TRUE(loaded.error.empty()) << loaded.error;
  EXPECT_TRUE(loaded.compilationUnits.empty());
  EXPECT_EQ(manifestToJson(loaded), manifestToJson(empty));
  std::filesystem::remove_all(root);
}

TEST(CaptureManifest, DeterministicOrdering) {
  Manifest manifest;
  manifest.compilationUnits.push_back(makeUnit("z.c", "tu-0002"));
  manifest.compilationUnits.push_back(makeUnit("a.c", "tu-0001"));
  const std::string first = manifestToJson(manifest);
  std::reverse(manifest.compilationUnits.begin(), manifest.compilationUnits.end());
  const std::string second = manifestToJson(manifest);
  EXPECT_EQ(first, second);
  const size_t a = first.find("a.c");
  const size_t z = first.find("z.c");
  ASSERT_NE(a, std::string::npos);
  ASSERT_NE(z, std::string::npos);
  EXPECT_LT(a, z); // canonical source ordering, independent of input order
}

TEST(CaptureManifest, ScanManifestSorted) {
  std::vector<ScanEntry> entries;
  entries.push_back(ScanEntry{"z.c", true});
  entries.push_back(ScanEntry{"a.c", true});
  entries.push_back(ScanEntry{"skip.h", false});
  auto manifest = manifestFromScan(entries);
  ASSERT_EQ(manifest.compilationUnits.size(), 2u);
  EXPECT_EQ(manifest.compilationUnits[0].source, "a.c");
  EXPECT_EQ(manifest.compilationUnits[0].id, "tu-0001");
  EXPECT_EQ(manifest.compilationUnits[1].source, "z.c");
  EXPECT_EQ(manifest.compilationUnits[1].id, "tu-0002");
  for (const ManifestUnit& unit : manifest.compilationUnits)
    EXPECT_EQ(unit.source.find("skip.h"), std::string::npos);
}

TEST(CaptureManifest, EscapingRoundTrip) {
  auto root = makeRoot("kagami_manifest_escaping");
  Manifest manifest;
  ManifestUnit unit = makeUnit("src/a.c", "tu-0001");
  unit.command = "clang -DNAME=\\\"quoted\\\" -c src/a.c";
  unit.defines = {"A=\\\"quoted\\\""};
  unit.includes = {"include\\util.h"};
  unit.output = "build\\a.o";
  manifest.compilationUnits.push_back(unit);

  const std::string path = (root / "manifest.json").string();
  std::string error;
  ASSERT_TRUE(saveManifest(manifest, path, error)) << error;
  auto loaded = loadManifest(path);
  ASSERT_TRUE(loaded.error.empty()) << loaded.error;
  ASSERT_EQ(loaded.compilationUnits.size(), 1u);
  EXPECT_EQ(loaded.compilationUnits[0].command, unit.command);
  EXPECT_EQ(loaded.compilationUnits[0].defines, unit.defines);
  EXPECT_EQ(loaded.compilationUnits[0].includes, unit.includes);
  EXPECT_EQ(loaded.compilationUnits[0].output, unit.output);
  std::filesystem::remove_all(root);
}

TEST(CaptureManifest, InvalidVersion) {
  auto root = makeRoot("kagami_manifest_invalid_version");
  const std::string path = (root / "manifest.json").string();
  writeFile(path, "{\n"
                  "  \"version\": 2,\n"
                  "  \"toolchain\": {\"id\": \"clang\"},\n"
                  "  \"compilationUnits\": []\n"
                  "}\n");
  auto loaded = loadManifest(path);
  EXPECT_NE(loaded.error.find("version"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CaptureManifest, MissingFile) {
  auto root = makeRoot("kagami_manifest_missing");
  auto loaded = loadManifest((root / "no-such-manifest.json").string());
  EXPECT_FALSE(loaded.error.empty());
  std::filesystem::remove_all(root);
}

TEST(CaptureManifest, SaveFailure) {
  auto root = makeRoot("kagami_manifest_save_failure");
  Manifest manifest;
  std::string error = "sentinel";
  EXPECT_FALSE(saveManifest(manifest, (root / "missing" / "manifest.json").string(), error));
  EXPECT_NE(error.find("cannot write"), std::string::npos);
  std::filesystem::remove_all(root);
}
