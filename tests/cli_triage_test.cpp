// tests/cli_triage_test.cpp — triage / rules / config CLI (T-61).

#include "cli/analyze.h"
#include "cli/triage.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace kagami;
using namespace kagami::analysis;
using namespace kagami::backend;
using namespace kagami::cli;

namespace {

DefectRecord makeDefectRecord(const std::string& id, const std::string& fingerprint,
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

TriageRecord makeTriageLog(const std::string& id, const std::string& defectId,
                           const std::string& fromState, const std::string& toState) {
  TriageRecord record;
  record.id = id;
  record.defectId = defectId;
  record.fromState = fromState;
  record.toState = toState;
  record.actor = "test";
  record.comment = "deterministic test log";
  record.at = "";
  return record;
}

class CliRulesStubChecker final : public Checker {
 public:
  explicit CliRulesStubChecker(CheckerMeta meta) : meta_(std::move(meta)) {}

  const CheckerMeta& meta() const override { return meta_; }

  std::vector<Defect> analyzeFunction(const ir::Node&, AnalysisBudget&) override { return {}; }

 private:
  CheckerMeta meta_;
};

std::unique_ptr<Checker> makeRulesStub(const std::string& id, const std::string& name,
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
  return std::make_unique<CliRulesStubChecker>(std::move(meta));
}

std::filesystem::path makeRoot(const std::string& name) {
  auto root = std::filesystem::temp_directory_path() / name;
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

void writeFile(const std::filesystem::path& path, const std::string& content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

} // namespace

TEST(CliTriage, ListFiltersAndErrors) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-z")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDefectRecord("df-z", "fp-z", "KGM-Z", "High", "new")))
      << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-a")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDefectRecord("df-a", "fp-a", "KGM-A", "Low", "confirmed")))
      << store.error;

  TriageOptions list;
  list.command = "list";
  auto all = triage(store, list);
  EXPECT_EQ(all.exitCode, 0);
  EXPECT_NE(all.output.find("defects: 2"), std::string::npos);
  const auto aPos = all.output.find("df-a");
  const auto zPos = all.output.find("df-z");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(zPos, std::string::npos);
  EXPECT_LT(aPos, zPos); // Store::listDefects is ORDER BY id

  TriageOptions confirmed;
  confirmed.command = "list";
  confirmed.state = "confirmed";
  auto filtered = triage(store, confirmed);
  EXPECT_EQ(filtered.exitCode, 0);
  EXPECT_NE(filtered.output.find("df-a"), std::string::npos);
  EXPECT_EQ(filtered.output.find("df-z"), std::string::npos);

  TriageOptions checker;
  checker.command = "list";
  checker.checker = "KGM-Z";
  auto byChecker = triage(store, checker);
  EXPECT_EQ(byChecker.exitCode, 0);
  EXPECT_NE(byChecker.output.find("df-z"), std::string::npos);
  EXPECT_EQ(byChecker.output.find("df-a"), std::string::npos);

  TriageOptions impact;
  impact.command = "list";
  impact.impact = "High";
  auto byImpact = triage(store, impact);
  EXPECT_EQ(byImpact.exitCode, 0);
  EXPECT_NE(byImpact.output.find("df-z"), std::string::npos);
  EXPECT_EQ(byImpact.output.find("df-a"), std::string::npos);

  TriageOptions badState;
  badState.command = "list";
  badState.state = "bogus";
  auto invalidState = triage(store, badState);
  EXPECT_EQ(invalidState.exitCode, 3);
  EXPECT_NE(invalidState.error.find("unknown state"), std::string::npos);

  TriageOptions badImpact;
  badImpact.command = "list";
  badImpact.impact = "high";
  auto invalidImpact = triage(store, badImpact);
  EXPECT_EQ(invalidImpact.exitCode, 3);
  EXPECT_NE(invalidImpact.error.find("unknown impact"), std::string::npos);

  Store closed;
  auto closedResult = triage(closed, list);
  EXPECT_EQ(closedResult.exitCode, 2);
  EXPECT_NE(closedResult.error.find("not open"), std::string::npos);
}

TEST(CliTriage, SetUpdatesStateAndLog) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-b")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDefectRecord("df-b", "fp-b", "KGM-B", "High", "new")))
      << store.error;

  TriageOptions set;
  set.command = "set";
  set.selector = "df-b";
  set.state = "confirmed";
  set.comment = "reviewed by cli";
  auto result = triage(store, set);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_NE(result.output.find("triage df-b: new -> confirmed"), std::string::npos);

  auto rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].id, "df-b");
  EXPECT_EQ(rows[0].state, "confirmed");

  auto logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 1u) << store.error;
  EXPECT_EQ(logs[0].defectId, "df-b");
  EXPECT_EQ(logs[0].fromState, "new");
  EXPECT_EQ(logs[0].toState, "confirmed");
  EXPECT_EQ(logs[0].actor, "cli");
  EXPECT_NE(logs[0].comment.find("reviewed by cli"), std::string::npos);
  EXPECT_TRUE(logs[0].at.empty()); // deterministic v0: no wall-clock timestamp

  TriageOptions log;
  log.command = "log";
  log.selector = "df-b";
  auto shown = triage(store, log);
  EXPECT_EQ(shown.exitCode, 0);
  EXPECT_NE(shown.output.find("triage logs: 1"), std::string::npos);
  EXPECT_NE(shown.output.find("reviewed by cli"), std::string::npos);
}

TEST(CliTriage, FingerprintSetAndUsageErrors) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.ensureSnapshot("snap-df-fp")) << store.error;
  ASSERT_TRUE(store.insertDefect(makeDefectRecord("df-fp", "fp-stable", "KGM-FP", "Low", "new")))
      << store.error;

  TriageOptions set;
  set.command = "set";
  set.selector = "fp-stable";
  set.state = "deferred";
  set.comment = "fingerprint triage";
  set.expires = "2027-01-01";
  auto result = triage(store, set);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_NE(result.output.find("triage fp-stable: new -> deferred"), std::string::npos);
  EXPECT_NE(result.output.find("expires: 2027-01-01 (not evaluated)"), std::string::npos);

  auto rows = store.listDefects();
  ASSERT_EQ(rows.size(), 1u) << store.error;
  EXPECT_EQ(rows[0].state, "deferred");
  auto logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 1u) << store.error;
  EXPECT_EQ(logs[0].defectId, "df-fp");
  EXPECT_NE(logs[0].comment.find("expires=2027-01-01"), std::string::npos);

  TriageOptions missingSelector;
  missingSelector.command = "set";
  missingSelector.state = "confirmed";
  auto noSelector = triage(store, missingSelector);
  EXPECT_EQ(noSelector.exitCode, 3);
  EXPECT_NE(noSelector.error.find("required"), std::string::npos);

  TriageOptions missingState;
  missingState.command = "set";
  missingState.selector = "df-fp";
  auto noState = triage(store, missingState);
  EXPECT_EQ(noState.exitCode, 3);
  EXPECT_NE(noState.error.find("required"), std::string::npos);

  TriageOptions badState;
  badState.command = "set";
  badState.selector = "df-fp";
  badState.state = "bogus";
  auto invalidState = triage(store, badState);
  EXPECT_EQ(invalidState.exitCode, 3);
  EXPECT_NE(invalidState.error.find("unknown state"), std::string::npos);

  TriageOptions missingDefect;
  missingDefect.command = "set";
  missingDefect.selector = "no-such";
  missingDefect.state = "confirmed";
  auto missing = triage(store, missingDefect);
  EXPECT_EQ(missing.exitCode, 3);
  EXPECT_NE(missing.error.find("defect not found"), std::string::npos);

  TriageOptions unknown;
  unknown.command = "unknown";
  auto unknownCommand = triage(store, unknown);
  EXPECT_EQ(unknownCommand.exitCode, 3);
  EXPECT_NE(unknownCommand.error.find("unknown triage command"), std::string::npos);

  TriageOptions noLogSelector;
  noLogSelector.command = "log";
  auto noLogSelectorResult = triage(store, noLogSelector);
  EXPECT_EQ(noLogSelectorResult.exitCode, 3);
  EXPECT_NE(noLogSelectorResult.error.find("defect id required"), std::string::npos);
}

TEST(CliTriage, StoreLogOrderingAndClosedStore) {
  Store store;
  ASSERT_TRUE(store.open()) << store.error;
  ASSERT_TRUE(store.insertTriageLog(makeTriageLog("triage-z", "df-z", "new", "fixed")))
      << store.error;
  ASSERT_TRUE(store.insertTriageLog(makeTriageLog("triage-a", "df-a", "new", "fp"))) << store.error;

  auto logs = store.listTriageLogs();
  ASSERT_EQ(logs.size(), 2u) << store.error;
  EXPECT_EQ(logs[0].id, "triage-a");
  EXPECT_EQ(logs[1].id, "triage-z");
  EXPECT_EQ(logs[0].defectId, "df-a");
  EXPECT_EQ(logs[1].defectId, "df-z");

  Store closed;
  auto closedLogs = closed.listTriageLogs();
  EXPECT_TRUE(closedLogs.empty());
  EXPECT_NE(closed.error.find("not open"), std::string::npos);
}

TEST(CliRules, ListShowSetAndErrors) {
  CheckerRegistry registry;
  ASSERT_TRUE(registry.add(makeRulesStub("KGM-Z-001", "Z_RULE", CheckerKind::Defect, true)));
  ASSERT_TRUE(registry.add(makeRulesStub("KGM-A-001", "A_RULE", CheckerKind::Rule, false)));

  RulesOptions list;
  list.command = "list";
  auto all = rules(registry, list);
  EXPECT_EQ(all.exitCode, 0);
  EXPECT_NE(all.output.find("rules: 2"), std::string::npos);
  const auto zPos = all.output.find("KGM-Z-001");
  const auto aPos = all.output.find("KGM-A-001");
  ASSERT_NE(zPos, std::string::npos);
  ASSERT_NE(aPos, std::string::npos);
  EXPECT_LT(zPos, aPos); // registry.all() preserves registration order

  RulesOptions enabledOnly;
  enabledOnly.command = "list";
  enabledOnly.enabledOnly = true;
  auto enabled = rules(registry, enabledOnly);
  EXPECT_EQ(enabled.exitCode, 0);
  EXPECT_NE(enabled.output.find("KGM-Z-001"), std::string::npos);
  EXPECT_EQ(enabled.output.find("KGM-A-001"), std::string::npos);

  RulesOptions show;
  show.command = "show";
  show.id = "A_RULE";
  auto shown = rules(registry, show);
  EXPECT_EQ(shown.exitCode, 0);
  EXPECT_NE(shown.output.find("KGM-A-001"), std::string::npos);
  EXPECT_NE(shown.output.find("A_RULE"), std::string::npos);

  RulesOptions missingShow;
  missingShow.command = "show";
  missingShow.id = "no-such";
  auto missing = rules(registry, missingShow);
  EXPECT_EQ(missing.exitCode, 2);
  EXPECT_NE(missing.error.find("rule not found"), std::string::npos);

  RulesOptions disable;
  disable.command = "set";
  disable.id = "KGM-Z-001";
  disable.enabled = 0;
  auto disabled = rules(registry, disable);
  EXPECT_EQ(disabled.exitCode, 0);
  EXPECT_NE(disabled.output.find("enabled=false"), std::string::npos);

  auto none = rules(registry, enabledOnly);
  EXPECT_EQ(none.exitCode, 0);
  EXPECT_NE(none.output.find("rules: 0"), std::string::npos);

  RulesOptions noEnabled;
  noEnabled.command = "set";
  noEnabled.id = "KGM-Z-001";
  auto noEnabledResult = rules(registry, noEnabled);
  EXPECT_EQ(noEnabledResult.exitCode, 3);
  EXPECT_NE(noEnabledResult.error.find("only --enabled"), std::string::npos);

  RulesOptions badImpact;
  badImpact.command = "set";
  badImpact.id = "KGM-Z-001";
  badImpact.enabled = 0;
  badImpact.impact = "High";
  auto impactResult = rules(registry, badImpact);
  EXPECT_EQ(impactResult.exitCode, 3);
  EXPECT_NE(impactResult.error.find("only --enabled"), std::string::npos);

  RulesOptions unknown;
  unknown.command = "set";
  unknown.id = "KGM-UNKNOWN";
  unknown.enabled = 0;
  auto unknownResult = rules(registry, unknown);
  EXPECT_EQ(unknownResult.exitCode, 2);
  EXPECT_NE(unknownResult.error.find("unknown checker"), std::string::npos);

  RulesOptions badKind;
  badKind.command = "list";
  badKind.kind = "style";
  auto badKindResult = rules(registry, badKind);
  EXPECT_EQ(badKindResult.exitCode, 3);
  EXPECT_NE(badKindResult.error.find("unknown kind"), std::string::npos);

  RulesOptions pack;
  pack.command = "list";
  pack.pack = "MISRA-C:2012";
  auto packResult = rules(registry, pack);
  EXPECT_EQ(packResult.exitCode, 3);
  EXPECT_NE(packResult.error.find("pack filter lands later"), std::string::npos);
}

TEST(CliRules, DefaultRegistryAndToggle) {
  CheckerRegistry registry;
  ASSERT_TRUE(registerDefaultCheckers(registry));
  ASSERT_EQ(registry.size(), 36u);

  RulesOptions list;
  list.command = "list";
  auto all = rules(registry, list);
  EXPECT_EQ(all.exitCode, 0);
  EXPECT_NE(all.output.find("rules: 36"), std::string::npos);

  RulesOptions show;
  show.command = "show";
  show.id = "KGM-LOG-001";
  auto shown = rules(registry, show);
  EXPECT_EQ(shown.exitCode, 0);
  EXPECT_NE(shown.output.find("DEAD_CODE"), std::string::npos);

  RulesOptions disable;
  disable.command = "set";
  disable.id = "KGM-LOG-001";
  disable.enabled = 0;
  auto disabled = rules(registry, disable);
  EXPECT_EQ(disabled.exitCode, 0);
  EXPECT_NE(disabled.output.find("enabled=false"), std::string::npos);

  RulesOptions enabledOnly;
  enabledOnly.command = "list";
  enabledOnly.enabledOnly = true;
  auto remaining = rules(registry, enabledOnly);
  EXPECT_EQ(remaining.exitCode, 0);
  EXPECT_NE(remaining.output.find("rules: 35"), std::string::npos);

  RulesOptions enable;
  enable.command = "set";
  enable.id = "KGM-LOG-001";
  enable.enabled = 1;
  auto enabled = rules(registry, enable);
  EXPECT_EQ(enabled.exitCode, 0);
  EXPECT_NE(enabled.output.find("enabled=true"), std::string::npos);
}

TEST(CliConfig, ShowValidateDeterministicSubset) {
  auto root = makeRoot("kagami_cli_config_show");
  const auto good = root / "good.yaml";
  writeFile(good, "checkLevel: 2\n"
                  "checkers:\n"
                  "  - KGM-Z-001: off\n"
                  "  - KGM-A-001: on\n"
                  "suppressions:\n"
                  "  - file: z.c\n"
                  "    line: 9\n"
                  "    checker: KGM-Z-001\n"
                  "  - file: a.c\n"
                  "    line: 3\n"
                  "    checker: KGM-A-001\n");

  ConfigOptions show;
  show.command = "show";
  show.path = good.generic_string();
  auto result = config(show);
  EXPECT_EQ(result.exitCode, 0);
  EXPECT_NE(result.output.find("checkLevel: 2"), std::string::npos);
  EXPECT_NE(result.output.find("checkerEnabled: 2"), std::string::npos);
  const auto aPos = result.output.find("checker\tKGM-A-001\ton");
  const auto zPos = result.output.find("checker\tKGM-Z-001\toff");
  ASSERT_NE(aPos, std::string::npos);
  ASSERT_NE(zPos, std::string::npos);
  EXPECT_LT(aPos, zPos); // std::map checker entries are emitted in key order
  const auto suppressionZ = result.output.find("suppression\tz.c");
  const auto suppressionA = result.output.find("suppression\ta.c");
  ASSERT_NE(suppressionZ, std::string::npos);
  ASSERT_NE(suppressionA, std::string::npos);
  EXPECT_LT(suppressionZ, suppressionA); // suppression vector order is preserved

  ConfigOptions validate;
  validate.command = "validate";
  validate.path = good.generic_string();
  auto valid = config(validate);
  EXPECT_EQ(valid.exitCode, 0);
  EXPECT_EQ(valid.output, "config ok\n");
  std::filesystem::remove_all(root);
}

TEST(CliConfig, ErrorsAndLaterCommands) {
  auto root = makeRoot("kagami_cli_config_errors");
  const auto bad = root / "bad.yaml";
  writeFile(bad, "checkLevel: 9\n");

  ConfigOptions show;
  show.command = "show";
  show.path = bad.generic_string();
  auto invalid = config(show);
  EXPECT_EQ(invalid.exitCode, 2);
  EXPECT_NE(invalid.error.find("invalid checkLevel"), std::string::npos);

  ConfigOptions missing;
  missing.command = "validate";
  missing.path = (root / "missing.yaml").generic_string();
  auto missingResult = config(missing);
  EXPECT_EQ(missingResult.exitCode, 2);
  EXPECT_NE(missingResult.error.find("cannot open"), std::string::npos);

  ConfigOptions noPath;
  noPath.command = "show";
  auto noPathResult = config(noPath);
  EXPECT_EQ(noPathResult.exitCode, 3);
  EXPECT_NE(noPathResult.error.find("config path required"), std::string::npos);

  ConfigOptions init;
  init.command = "init";
  init.path.clear(); // v0 rejects init before path validation
  auto initResult = config(init);
  EXPECT_EQ(initResult.exitCode, 3);
  EXPECT_NE(initResult.error.find("config init lands later"), std::string::npos);

  ConfigOptions unknown;
  unknown.command = "unknown";
  unknown.path = bad.generic_string();
  auto unknownResult = config(unknown);
  EXPECT_EQ(unknownResult.exitCode, 3);
  EXPECT_NE(unknownResult.error.find("unknown config command"), std::string::npos);
  std::filesystem::remove_all(root);
}
