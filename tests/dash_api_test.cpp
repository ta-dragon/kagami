// tests/dash_api_test.cpp — REST API v0 endpoint cores (T-64).

#include "dashboard/api.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::backend;
using namespace kagami::dashboard;

namespace {

ApiOptions makeApiOptions(const std::string& path) {
  ApiOptions options;
  options.path = path;
  return options;
}

DefectRecord makeDashDefect(const std::string& id, const std::string& fingerprint,
                            const std::string& checker, const std::string& impact,
                            const std::string& state) {
  DefectRecord record;
  record.id = id;
  record.snapshotId = "snap-" + id;
  record.fingerprint = fingerprint;
  record.checkerId = checker;
  record.integrity = 3;
  record.impact = impact;
  record.state = state;
  record.firstSnapshotId = "snap-first";
  record.lastSnapshotId = "snap-last";
  record.occurrenceCount = 1;
  return record;
}

SnapshotRecord makeDashSnapshot(const std::string& id, const std::string& project) {
  SnapshotRecord record;
  record.id = id;
  record.project = project;
  record.createdAt = "2026-12-27T00:00:00Z";
  record.captureHash = "hash-" + id;
  record.toolchain = "clang-test";
  record.statsJson = "{\"functions\":1}";
  return record;
}

class DashApiStubChecker final : public Checker {
 public:
  explicit DashApiStubChecker(CheckerMeta meta) : meta_(std::move(meta)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node&, AnalysisBudget&) override { return {}; }

 private:
  CheckerMeta meta_;
};

std::unique_ptr<Checker> makeDashApiStub(const std::string& id, const std::string& name,
                                         CheckerKind kind, bool enabled) {
  CheckerMeta meta;
  meta.id = id;
  meta.name = name;
  meta.kind = kind;
  meta.category = "test";
  meta.engine = EngineKind::Symbolic;
  meta.integrity = 2;
  meta.impact = Impact::Low;
  meta.defaultEnabled = enabled;
  return std::make_unique<DashApiStubChecker>(std::move(meta));
}

} // namespace

TEST(Dash, Api) {
  // Empty stores/registries have deterministic empty JSON arrays.
  Store emptyStore;
  ASSERT_TRUE(emptyStore.open()) << emptyStore.error;
  CheckerRegistry emptyRegistry;
  auto emptyDefectsOptions = makeApiOptions("/api/defects");
  auto emptyDefects = api(emptyStore, emptyRegistry, emptyDefectsOptions);
  EXPECT_EQ(emptyDefects.exitCode, 0);
  EXPECT_EQ(emptyDefects.output, "[]");
  auto emptySnapshotsOptions = makeApiOptions("/api/snapshots");
  auto emptySnapshots = api(emptyStore, emptyRegistry, emptySnapshotsOptions);
  EXPECT_EQ(emptySnapshots.exitCode, 0);
  EXPECT_EQ(emptySnapshots.output, "[]");
  auto emptyRulesOptions = makeApiOptions("/api/rules");
  auto emptyRules = api(emptyStore, emptyRegistry, emptyRulesOptions);
  EXPECT_EQ(emptyRules.exitCode, 0);
  EXPECT_EQ(emptyRules.output, "[]");

  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  CheckerRegistry registry;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-z")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDashDefect("df-z", "fp-z", "KGM-Z", "High", "new")))
      << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-m")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDashDefect("df-m", "fp-m", "KGM-M", "Medium", "fp")))
      << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDashDefect("df-a", "fp-a", "KGM-A", "Low", "confirmed")))
      << store.error;

  // Store::listDefects is ORDER BY id; the API preserves that order and the
  // flat T-49 fields, including numeric integrity/occurrence fields.
  auto allOptions = makeApiOptions("/api/defects");
  auto all = api(store, registry, allOptions);
  EXPECT_EQ(all.exitCode, 0);
  const auto aPos = all.output.find("\"id\":\"df-a\"");
  const auto mPos = all.output.find("\"id\":\"df-m\"");
  const auto zPos = all.output.find("\"id\":\"df-z\"");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(mPos, std::string::npos);
  ASSERT_NE(zPos, std::string::npos);
  EXPECT_LT(aPos, mPos);
  EXPECT_LT(mPos, zPos);
  EXPECT_NE(all.output.find("\"integrity\":3"), std::string::npos);
  EXPECT_NE(all.output.find("\"occurrenceCount\":1"), std::string::npos);

  auto confirmedOptions = makeApiOptions("/api/defects");
  confirmedOptions.state = "confirmed";
  auto confirmed = api(store, registry, confirmedOptions);
  EXPECT_EQ(confirmed.exitCode, 0);
  EXPECT_NE(confirmed.output.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_EQ(confirmed.output.find("\"id\":\"df-m\""), std::string::npos);
  EXPECT_EQ(confirmed.output.find("\"id\":\"df-z\""), std::string::npos);

  auto highOptions = makeApiOptions("/api/defects");
  highOptions.impact = "High";
  auto high = api(store, registry, highOptions);
  EXPECT_EQ(high.exitCode, 0);
  EXPECT_EQ(high.output.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_EQ(high.output.find("\"id\":\"df-m\""), std::string::npos);
  EXPECT_NE(high.output.find("\"id\":\"df-z\""), std::string::npos);

  auto checkerOptions = makeApiOptions("/api/defects");
  checkerOptions.checker = "KGM-Z";
  auto byChecker = api(store, registry, checkerOptions);
  EXPECT_EQ(byChecker.exitCode, 0);
  EXPECT_EQ(byChecker.output.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_EQ(byChecker.output.find("\"id\":\"df-m\""), std::string::npos);
  EXPECT_NE(byChecker.output.find("\"id\":\"df-z\""), std::string::npos);

  auto badStateOptions = makeApiOptions("/api/defects");
  badStateOptions.state = "bogus";
  auto badState = api(store, registry, badStateOptions);
  EXPECT_EQ(badState.exitCode, 3);
  EXPECT_EQ(badState.httpStatus, 400);
  EXPECT_EQ(badState.error, "unknown state: bogus");

  auto badImpactOptions = makeApiOptions("/api/defects");
  badImpactOptions.impact = "high";
  auto badImpact = api(store, registry, badImpactOptions);
  EXPECT_EQ(badImpact.exitCode, 3);
  EXPECT_EQ(badImpact.httpStatus, 400);
  EXPECT_EQ(badImpact.error, "unknown impact: high");

  // The remaining query filters are explicit v0 limitations, not silently
  // ignored filters.
  for (int filter = 0; filter < 4; ++filter) {
    auto options = makeApiOptions("/api/defects");
    if (filter == 0)
      options.pack = "MISRA-C:2012";
    else if (filter == 1)
      options.file = "src/a.c";
    else if (filter == 2)
      options.cwe = "476";
    else
      options.q = "null";
    auto result = api(store, registry, options);
    EXPECT_EQ(result.exitCode, 3);
    EXPECT_EQ(result.httpStatus, 400);
    EXPECT_EQ(result.error, "pack/file/cwe/q filters land later");
  }

  // Paging is applied after filtering and preserves Store ORDER BY id order.
  auto pageOptions = makeApiOptions("/api/defects");
  pageOptions.offset = 1;
  pageOptions.limit = 1;
  auto page = api(store, registry, pageOptions);
  EXPECT_EQ(page.exitCode, 0);
  EXPECT_EQ(page.output.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_NE(page.output.find("\"id\":\"df-m\""), std::string::npos);
  EXPECT_EQ(page.output.find("\"id\":\"df-z\""), std::string::npos);

  auto firstOptions = makeApiOptions("/api/defects");
  firstOptions.limit = 1;
  auto first = api(store, registry, firstOptions);
  EXPECT_EQ(first.exitCode, 0);
  EXPECT_NE(first.output.find("\"id\":\"df-a\""), std::string::npos);
  EXPECT_EQ(first.output.find("\"id\":\"df-m\""), std::string::npos);
  EXPECT_EQ(first.output.find("\"id\":\"df-z\""), std::string::npos);

  auto beyondOptions = makeApiOptions("/api/defects");
  beyondOptions.offset = 99;
  auto beyond = api(store, registry, beyondOptions);
  EXPECT_EQ(beyond.exitCode, 0);
  EXPECT_EQ(beyond.output, "[]");

  Store closed;
  auto closedOptions = makeApiOptions("/api/defects");
  auto closedResult = api(closed, registry, closedOptions);
  EXPECT_EQ(closedResult.exitCode, 2);
  EXPECT_EQ(closedResult.httpStatus, 500);
  EXPECT_NE(closedResult.error.find("not open"), std::string::npos);

  // Snapshots use the same Store ORDER BY id contract and JSON string
  // escaping; statsJson remains a flat string field in the T-49 subset.
  ASSERT_TRUE(store.insertSnapshot(makeDashSnapshot("snap-z", "z-project"))) << store.error;
  ASSERT_TRUE(store.insertSnapshot(makeDashSnapshot("snap-a", "a-project"))) << store.error;
  auto snapshotsOptions = makeApiOptions("/api/snapshots");
  auto snapshotsResult = api(store, registry, snapshotsOptions);
  EXPECT_EQ(snapshotsResult.exitCode, 0);
  const auto snapAPos = snapshotsResult.output.find("\"id\":\"snap-a\"");
  const auto snapZPos = snapshotsResult.output.find("\"id\":\"snap-z\"");
  ASSERT_NE(snapAPos, std::string::npos);
  ASSERT_NE(snapZPos, std::string::npos);
  EXPECT_LT(snapAPos, snapZPos);
  EXPECT_NE(snapshotsResult.output.find("\"statsJson\""), std::string::npos);

  ASSERT_TRUE(store.insertSnapshot(makeDashSnapshot("snap-escape", "line\nnext"))) << store.error;
  auto escaped = api(store, registry, snapshotsOptions);
  EXPECT_EQ(escaped.exitCode, 0);
  EXPECT_EQ(escaped.output.find("line\nnext"), std::string::npos);
  EXPECT_NE(escaped.output.find("line\\nnext"), std::string::npos);

  auto filterOnSnapshotsOptions = makeApiOptions("/api/snapshots");
  filterOnSnapshotsOptions.impact = "High";
  auto filterOnSnapshots = api(store, registry, filterOnSnapshotsOptions);
  EXPECT_EQ(filterOnSnapshots.exitCode, 3);
  EXPECT_EQ(filterOnSnapshots.httpStatus, 400);
  EXPECT_EQ(filterOnSnapshots.error, "defect filters/paging require /api/defects");

  // Rules preserve registry registration order, just like the T-61 rules
  // CLI, and expose both default and current enabled metadata.
  CheckerRegistry rulesRegistry;
  ASSERT_TRUE(rulesRegistry.add(makeDashApiStub("KGM-Z-001", "Z_RULE", CheckerKind::Defect, true)));
  ASSERT_TRUE(rulesRegistry.add(makeDashApiStub("KGM-A-001", "A_RULE", CheckerKind::Rule, false)));
  auto rulesOptions = makeApiOptions("/api/rules");
  auto rulesResult = api(store, rulesRegistry, rulesOptions);
  EXPECT_EQ(rulesResult.exitCode, 0);
  const auto zRulePos = rulesResult.output.find("KGM-Z-001");
  const auto aRulePos = rulesResult.output.find("KGM-A-001");
  ASSERT_NE(zRulePos, std::string::npos);
  ASSERT_NE(aRulePos, std::string::npos);
  EXPECT_LT(zRulePos, aRulePos);
  EXPECT_NE(rulesResult.output.find("\"kind\":\"defect\""), std::string::npos);
  EXPECT_NE(rulesResult.output.find("\"kind\":\"rule\""), std::string::npos);
  EXPECT_NE(rulesResult.output.find("\"defaultEnabled\":true"), std::string::npos);
  EXPECT_NE(rulesResult.output.find("\"defaultEnabled\":false"), std::string::npos);
  EXPECT_NE(rulesResult.output.find("\"enabled\":true"), std::string::npos);
  EXPECT_NE(rulesResult.output.find("\"enabled\":false"), std::string::npos);

  ASSERT_TRUE(rulesRegistry.setEnabled("KGM-A-001", true));
  auto enabledRules = api(store, rulesRegistry, rulesOptions);
  EXPECT_EQ(enabledRules.exitCode, 0);
  const auto enabledAPos = enabledRules.output.find("KGM-A-001");
  ASSERT_NE(enabledAPos, std::string::npos);
  const std::string aRuleBody = enabledRules.output.substr(enabledAPos);
  EXPECT_NE(aRuleBody.find("\"defaultEnabled\":false"), std::string::npos);
  EXPECT_NE(aRuleBody.find("\"enabled\":true"), std::string::npos);

  auto badRulesOptions = makeApiOptions("/api/rules");
  badRulesOptions.impact = "High";
  auto badRules = api(store, rulesRegistry, badRulesOptions);
  EXPECT_EQ(badRules.exitCode, 3);
  EXPECT_EQ(badRules.httpStatus, 400);
  EXPECT_EQ(badRules.error, "defect filters/paging require /api/defects");

  auto unknownOptions = makeApiOptions("/api/nope");
  auto unknown = api(store, rulesRegistry, unknownOptions);
  EXPECT_EQ(unknown.exitCode, 3);
  EXPECT_EQ(unknown.httpStatus, 404);
  EXPECT_EQ(unknown.error, "unknown API path: /api/nope");

  auto postOptions = makeApiOptions("/api/rules");
  postOptions.method = "POST";
  auto post = api(store, rulesRegistry, postOptions);
  EXPECT_EQ(post.exitCode, 3);
  EXPECT_EQ(post.httpStatus, 400);
  EXPECT_EQ(post.error, "only GET is supported in v0");

  ApiOptions noPath;
  auto noPathResult = api(store, rulesRegistry, noPath);
  EXPECT_EQ(noPathResult.exitCode, 3);
  EXPECT_EQ(noPathResult.httpStatus, 400);
  EXPECT_EQ(noPathResult.error, "api path required");
}
