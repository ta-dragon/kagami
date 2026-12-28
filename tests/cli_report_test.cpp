// tests/cli_report_test.cpp — report / snapshot / diff CLI (T-60).

#include "cli/report.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace kagami;
using namespace kagami::backend;
using namespace kagami::cli;

namespace {

SnapshotRecord makeSnapshot(const std::string& id) {
  SnapshotRecord record;
  record.id = id;
  record.project = "project-" + id;
  record.createdAt = "2026-12-27T00:00:00Z";
  record.captureHash = "capture-" + id;
  record.toolchain = "clang-test";
  record.statsJson = "{\"tu\":1}";
  return record;
}

DefectRecord makeDefect(const std::string& id, const std::string& fingerprint,
                        const std::string& checker, int integrity) {
  DefectRecord record;
  record.id = id;
  record.fingerprint = fingerprint;
  record.checkerId = checker;
  record.integrity = integrity;
  record.impact = integrity >= 3 ? "High" : "Low";
  record.state = "new";
  record.occurrenceCount = 1;
  return record;
}

bool makeStoreWithDefect(Store& store, const std::string& id) {
  if (!store.open())
    return false;
  auto snapshot = makeSnapshot(id);
  auto defect = makeDefect("df-" + id, "fp-" + id, "KGM-" + id, 4);
  return createSnapshot(store, snapshot, {defect});
}

std::filesystem::path makeRoot(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

std::string readFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::stringstream buffer;
  buffer << in.rdbuf();
  return buffer.str();
}

} // namespace

TEST(CliStore, ReportJsonSuccess) {
  auto root = makeRoot("kagami_cli_report_json");
  Store store;
  ASSERT_TRUE(makeStoreWithDefect(store, "snap-json")) << store.error;

  ReportCliOptions options;
  options.snapshotId = "snap-json";
  options.format = "json";
  options.out = (root / "report.json").string();
  auto result = kagami::cli::report(store, options);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  EXPECT_EQ(result.defectsFiltered, 0u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  EXPECT_NE(json.find("df-snap-json"), std::string::npos);
  EXPECT_NE(json.find("fp-snap-json"), std::string::npos);
  EXPECT_NE(json.find("KGM-snap-json"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliStore, ReportHtmlSuccess) {
  auto root = makeRoot("kagami_cli_report_html");
  Store store;
  ASSERT_TRUE(makeStoreWithDefect(store, "snap-html")) << store.error;

  ReportCliOptions options;
  options.snapshotId = "snap-html";
  options.format = "html";
  options.out = (root / "report.html").string();
  auto result = kagami::cli::report(store, options);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string html = readFile(options.out);
  EXPECT_NE(html.find("<!doctype html>"), std::string::npos);
  EXPECT_NE(html.find("KGM-snap-html"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliStore, ReportSarifSuccess) {
  auto root = makeRoot("kagami_cli_report_sarif");
  Store store;
  ASSERT_TRUE(makeStoreWithDefect(store, "snap-sarif")) << store.error;

  ReportCliOptions options;
  options.snapshotId = "snap-sarif";
  options.format = "sarif";
  options.out = (root / "report.sarif").string();
  auto result = kagami::cli::report(store, options);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string sarif = readFile(options.out);
  EXPECT_NE(sarif.find("2.1.0"), std::string::npos);
  EXPECT_NE(sarif.find("partialFingerprints"), std::string::npos);
  EXPECT_NE(sarif.find("fp-snap-sarif"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliStore, ReportIntegrityFilter) {
  auto root = makeRoot("kagami_cli_report_filter");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto snapshot = makeSnapshot("snap-filter");
  auto low = makeDefect("df-low", "fp-low", "KGM-LOW", 1);
  auto high = makeDefect("df-high", "fp-high", "KGM-HIGH", 4);
  ASSERT_TRUE(createSnapshot(store, snapshot, {low, high})) << store.error;

  ReportCliOptions options;
  options.snapshotId = "snap-filter";
  options.format = "json";
  options.out = (root / "filtered.json").string();
  options.minIntegrity = 4;
  auto result = kagami::cli::report(store, options);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_EQ(result.reportPath, options.out);
  EXPECT_EQ(result.defectsReported, 1u);
  EXPECT_EQ(result.defectsFiltered, 1u);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  EXPECT_NE(json.find("df-high"), std::string::npos);
  EXPECT_NE(json.find("KGM-HIGH"), std::string::npos);
  EXPECT_EQ(json.find("df-low"), std::string::npos);
  EXPECT_EQ(json.find("KGM-LOW"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliStore, ReportInvalidIntegrity) {
  auto root = makeRoot("kagami_cli_report_invalid");
  Store store; // validation happens before Store access
  for (int value : {0, 5}) {
    ReportCliOptions options;
    options.format = "json";
    options.out = (root / "invalid.json").string();
    options.minIntegrity = value;
    auto result = kagami::cli::report(store, options);
    EXPECT_EQ(result.exitCode, 3);
    EXPECT_EQ(result.error, "min-integrity must be in 1..4");
    EXPECT_TRUE(result.reportPath.empty());
  }
  std::filesystem::remove_all(root);
}

TEST(CliStore, SnapshotListShowJson) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(createSnapshot(store, makeSnapshot("snap-z"), {})) << store.error;
  ASSERT_TRUE(createSnapshot(store, makeSnapshot("snap-a"), {})) << store.error;

  SnapshotCliOptions list;
  list.command = "list";
  list.json = true;
  list.limit = 1;
  auto limited = kagami::cli::snapshot(store, list);
  EXPECT_EQ(limited.exitCode, 0);
  EXPECT_NE(limited.output.find("snap-a"), std::string::npos);
  EXPECT_EQ(limited.output.find("snap-z"), std::string::npos);

  list.limit = 0;
  auto all = kagami::cli::snapshot(store, list);
  EXPECT_EQ(all.exitCode, 0);
  const auto aPos = all.output.find("snap-a");
  const auto zPos = all.output.find("snap-z");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(zPos, std::string::npos);
  EXPECT_LT(aPos, zPos); // Store listing is ORDER BY id

  SnapshotCliOptions show;
  show.command = "show";
  show.id = "snap-a";
  show.json = true;
  auto shown = kagami::cli::snapshot(store, show);
  EXPECT_EQ(shown.exitCode, 0);
  EXPECT_NE(shown.output.find("\"id\":\"snap-a\""), std::string::npos);
  EXPECT_NE(shown.output.find("project"), std::string::npos);
  EXPECT_NE(shown.output.find("createdAt"), std::string::npos);
  const auto idPos = shown.output.find("\"id\"");
  const auto projectPos = shown.output.find("project");
  const auto createdPos = shown.output.find("createdAt");
  ASSERT_NE(idPos, std::string::npos);
  ASSERT_NE(projectPos, std::string::npos);
  ASSERT_NE(createdPos, std::string::npos);
  EXPECT_LT(idPos, projectPos);
  EXPECT_LT(projectPos, createdPos);

  show.id = "no-such";
  auto missing = kagami::cli::snapshot(store, show);
  EXPECT_EQ(missing.exitCode, 3);
  EXPECT_NE(missing.error.find("not found"), std::string::npos);
}

TEST(CliStore, SnapshotDeleteExport) {
  auto root = makeRoot("kagami_cli_snapshot_delete_export");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto delSnapshot = makeSnapshot("snap-del");
  auto delDefect = makeDefect("df-del", "fp-del", "KGM-DEL", 3);
  ASSERT_TRUE(createSnapshot(store, delSnapshot, {delDefect})) << store.error;

  SnapshotCliOptions remove;
  remove.command = "delete";
  remove.ids = {"snap-del", "snap-del"}; // duplicate ids are sorted/deduplicated
  auto removed = kagami::cli::snapshot(store, remove);
  EXPECT_EQ(removed.exitCode, 0);
  EXPECT_NE(removed.output.find("deleted snap-del"), std::string::npos);
  EXPECT_TRUE(store.listSnapshots().empty());
  EXPECT_TRUE(store.listDefects("snap-del").empty());

  remove.ids = {"no-such"};
  auto missingRemove = kagami::cli::snapshot(store, remove);
  EXPECT_EQ(missingRemove.exitCode, 3);
  EXPECT_NE(missingRemove.error.find("not found"), std::string::npos);

  auto expSnapshot = makeSnapshot("snap-exp");
  auto expDefect = makeDefect("df-exp", "fp-exp", "KGM-EXP", 4);
  ASSERT_TRUE(createSnapshot(store, expSnapshot, {expDefect})) << store.error;
  SnapshotCliOptions exportOptions;
  exportOptions.command = "export";
  exportOptions.id = "snap-exp";
  exportOptions.out = (root / "export.json").string();
  auto exported = kagami::cli::snapshot(store, exportOptions);
  EXPECT_EQ(exported.exitCode, 0);
  EXPECT_EQ(exported.reportPath, exportOptions.out);
  ASSERT_TRUE(std::filesystem::exists(exportOptions.out));
  const std::string json = readFile(exportOptions.out);
  EXPECT_NE(json.find("df-exp"), std::string::npos);
  EXPECT_NE(json.find("KGM-EXP"), std::string::npos);

  exportOptions.id = "no-such";
  auto missing = kagami::cli::snapshot(store, exportOptions);
  EXPECT_EQ(missing.exitCode, 3);
  EXPECT_NE(missing.error.find("not found"), std::string::npos);
  std::filesystem::remove_all(root);
}

TEST(CliStore, DiffJsonTableAndErrors) {
  auto root = makeRoot("kagami_cli_diff");
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  auto base = makeSnapshot("snap-base");
  auto target = makeSnapshot("snap-target");
  auto fixed = makeDefect("df-fixed", "fp-fixed", "KGM-FIXED", 3);
  auto commonBase = makeDefect("df-common-base", "fp-common", "KGM-COMMON", 2);
  auto added = makeDefect("df-added", "fp-added", "KGM-ADDED", 4);
  auto commonTarget = makeDefect("df-common-target", "fp-common", "KGM-COMMON", 2);
  ASSERT_TRUE(createSnapshot(store, base, {fixed, commonBase})) << store.error;
  ASSERT_TRUE(createSnapshot(store, target, {added, commonTarget})) << store.error;

  DiffCliOptions options;
  options.base = "snap-base";
  options.target = "snap-target";
  options.format = "json";
  options.out = (root / "diff.json").string();
  auto jsonResult = kagami::cli::diff(store, options);
  EXPECT_EQ(jsonResult.exitCode, 0);
  EXPECT_EQ(jsonResult.outPath, options.out);
  ASSERT_TRUE(std::filesystem::exists(options.out));
  const std::string json = readFile(options.out);
  EXPECT_NE(json.find("fp-added"), std::string::npos);
  EXPECT_NE(json.find("fp-fixed"), std::string::npos);
  const auto addedPos = json.find("\"added\"");
  const auto fixedPos = json.find("\"fixed\"");
  ASSERT_NE(addedPos, std::string::npos);
  ASSERT_NE(fixedPos, std::string::npos);
  EXPECT_LT(addedPos, fixedPos);

  options.format = "table";
  options.out.clear();
  auto table = kagami::cli::diff(store, options);
  EXPECT_EQ(table.exitCode, 0);
  EXPECT_NE(table.output.find("added: 1"), std::string::npos);
  EXPECT_NE(table.output.find("fixed: 1"), std::string::npos);
  EXPECT_NE(table.output.find("fp-added"), std::string::npos);
  EXPECT_NE(table.output.find("fp-fixed"), std::string::npos);

  options.base = "no-such";
  auto missing = kagami::cli::diff(store, options);
  EXPECT_EQ(missing.exitCode, 3);
  EXPECT_NE(missing.error.find("not found"), std::string::npos);

  options.base = "snap-target";
  options.target = "snap-target";
  options.format = "json";
  auto same = kagami::cli::diff(store, options);
  EXPECT_EQ(same.exitCode, 0);
  EXPECT_EQ(same.output.rfind("{\"added\":[],\"fixed\":[],\"unchanged\":[{", 0), 0u) << same.output;
  EXPECT_NE(same.output.find("\"unknown\":[]}"), std::string::npos) << same.output;
  std::filesystem::remove_all(root);
}
