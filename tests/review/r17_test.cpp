// docs/review/0001 R17 detection tests (T-76).
#include "review/support.h"

TEST(R17, SameDefectIdMayExistInTwoSnapshots) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::DefectRecord d;
  d.id = "df-1";
  d.fingerprint = "fp";
  d.checkerId = "KGM-NUL-001";
  d.impact = "High";
  d.state = "new";
  backend::SnapshotRecord s1, s2;
  s1.id = "s1";
  s2.id = "s2";
  ASSERT_TRUE(backend::createSnapshot(s, s1, {d})) << s.error;
  EXPECT_TRUE(backend::createSnapshot(s, s2, {d})) << s.error;
  EXPECT_EQ(s.listDefects("s2").size(), 1u);
}

TEST(R17, DiffKeepsMultiplicity) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::DefectRecord a, b;
  a.id = "1";
  b.id = "2";
  a.fingerprint = b.fingerprint = "same";
  backend::SnapshotRecord base, target;
  base.id = "base";
  target.id = "target";
  ASSERT_TRUE(backend::createSnapshot(s, base, {}));
  ASSERT_TRUE(backend::createSnapshot(s, target, {a, b})) << s.error;
  EXPECT_EQ(backend::compareSnapshots(s, "base", "target").added.size(), 2u);
}

// ---- remaining done criteria ----------------------------------------------

#include "report/json.h"

#include <sqlite3.h>

namespace {
/// Run SQL on the DB file behind the Store's back; returns the first integer.
int sql(const std::string& db, const std::string& text) {
  sqlite3* h = nullptr;
  EXPECT_EQ(sqlite3_open(db.c_str(), &h), SQLITE_OK);
  int value = 0;
  char* message = nullptr;
  const int rc = sqlite3_exec(
      h, text.c_str(),
      [](void* out, int, char** column, char**) {
        *static_cast<int*>(out) = column[0] ? std::atoi(column[0]) : 0;
        return 0;
      },
      &value, &message);
  EXPECT_EQ(rc, SQLITE_OK) << (message ? message : "") << "\n" << text;
  sqlite3_free(message);
  sqlite3_close(h);
  return value;
}

std::vector<analysis::AnalysisResult> sample() {
  analysis::Defect d;
  d.checker = {"KGM-NUL-001", "FORWARD_NULL"};
  d.taxonomy.cwe = {476, 690};
  d.taxonomy.standards = {{"CERT", {"EXP34-C", "X"}}, {"MISRA", {}}};
  d.integrity = 3;
  d.impact = analysis::Impact::High;
  d.location = {"src/a \"q\".c", 4, 7};
  d.function = "f";
  d.definitionFile = "a.c";
  d.functionSignature = "f|int (void)|";
  d.sinkAnchor = "(Unary *)->x,";
  d.events = {{0, "assign", "p", "null", "", false, false, {"a.c", 2, 3}},
              {1, "branch", "p", "", "p == 0", true, false, {"a.c", 3, 1}},
              {2, "deref", "p", "", "", false, false, {"a.c", 4, 7}}};
  d.notes = {"one", "two\nlines"};
  analysis::Defect low = d;
  low.integrity = 1;
  low.events.clear();
  low.notes.clear();
  std::vector<analysis::AnalysisResult> results = {{"f", "a.c", {d, low}}, {"clean", "a.c", {}}};
  backend::assignFingerprints(results);
  return results;
}

backend::SnapshotRecord snapshot(const std::string& id) {
  backend::SnapshotRecord s;
  s.id = id;
  return s;
}
} // namespace

TEST(R17, ReportFromDbEqualsDirectReport) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  auto results = sample();
  ASSERT_TRUE(backend::saveSnapshot(s, snapshot("s1"), results)) << s.error;
  for (auto& r : results)
    for (auto& d : r.defects)
      d.firstSnapshot = d.lastSnapshot = "s1"; // store-owned fields
  for (int minIntegrity : {1, 3}) {
    report::ReportOptions options;
    options.minIntegrity = minIntegrity;
    const auto direct = report::makeReport(results, options);
    const auto stored = report::makeReport(s, options);
    ASSERT_TRUE(stored.error.empty()) << stored.error;
    EXPECT_EQ(report::reportToJson(stored), report::reportToJson(direct));
    EXPECT_EQ(report::sarifToJson(stored).json, report::sarifToJson(direct).json);
  }
}

TEST(R17, AnalyzedSourceSurvivesTheDbRoundTrip) {
  auto defects = analyzeSource("int f(void){ int *p=0; return *p; }\n");
  ASSERT_FALSE(defects.empty());
  std::vector<analysis::AnalysisResult> results = {{"f", "t.c", defects}};
  backend::assignFingerprints(results);
  backend::Store s;
  ASSERT_TRUE(s.open());
  ASSERT_TRUE(backend::saveSnapshot(s, snapshot("s1"), results)) << s.error;
  for (auto& d : results[0].defects)
    d.firstSnapshot = d.lastSnapshot = "s1";
  EXPECT_EQ(report::reportToJson(report::makeReport(s)),
            report::reportToJson(report::makeReport(results)));
}

TEST(R17, DeletingASnapshotLeavesNoRowBehind) {
  TempDir t;
  const std::string db = t.path("k.db");
  {
    backend::Store s;
    ASSERT_TRUE(s.open(db)) << s.error;
    backend::CompilationUnitRecord unit;
    unit.id = "cu-1";
    unit.diagJson = "[{\"severity\":\"error\"}]";
    ASSERT_TRUE(backend::saveSnapshot(s, snapshot("gone"), sample(), {unit})) << s.error;
    auto carried = backend::toRecord(sample()[0].defects[0]);
    carried.firstSnapshotId = "gone";
    ASSERT_TRUE(backend::createSnapshot(s, snapshot("kept"), {carried})) << s.error;
  }
  sql(db, "PRAGMA foreign_keys=ON; DELETE FROM snapshot WHERE id='gone'");
  for (const char* table : {"compilation_unit", "\"function\"", "defect", "defect_event",
                            "defect_location", "defect_note"})
    EXPECT_EQ(sql(db, std::string("SELECT COUNT(*) FROM ") + table + " WHERE snapshot_id='gone'"),
              0)
        << table;
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM defect WHERE first_snapshot_id='gone' "
                    "OR last_snapshot_id='gone'"),
            0);
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM issue"), 1); // only the one still occurring
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM pragma_foreign_key_check"), 0);
  EXPECT_EQ(sql(db, "PRAGMA user_version"), 2);
}

TEST(R17, FailedWriteRollsEverythingBack) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  auto results = sample();
  results[0].defects[1].id = results[0].defects[0].id; // primary key clash mid-write
  EXPECT_FALSE(backend::saveSnapshot(s, snapshot("s1"), results));
  EXPECT_FALSE(s.error.empty());
  EXPECT_TRUE(s.listSnapshots().empty());
  EXPECT_TRUE(s.listResults().empty());
  EXPECT_TRUE(s.listDefects().empty());
  EXPECT_TRUE(backend::saveSnapshot(s, snapshot("s1"), sample())) << s.error;
}

TEST(R17, RowWithoutItsSnapshotIsRejected) {
  backend::Store s;
  ASSERT_TRUE(s.open());
  backend::DefectRecord d;
  d.id = "df-1";
  d.fingerprint = "fp";
  d.snapshotId = "nowhere";
  EXPECT_FALSE(s.insertDefect(d));
  EXPECT_TRUE(s.listDefects().empty());
}

namespace {
/// The schema of the releases without PRAGMA user_version.
const char* kOldSchema =
    "CREATE TABLE snapshot(id TEXT PRIMARY KEY, project TEXT, created_at TEXT, capture_hash TEXT,"
    " toolchain TEXT, stats_json TEXT);"
    "CREATE TABLE compilation_unit(id TEXT PRIMARY KEY, snapshot_id TEXT, source_path TEXT,"
    " language TEXT, std TEXT, command TEXT, content_hash TEXT, diag_json TEXT);"
    "CREATE TABLE defect(id TEXT PRIMARY KEY, snapshot_id TEXT, fingerprint TEXT, checker_id TEXT,"
    " integrity INTEGER, impact TEXT, state TEXT, first_snapshot_id TEXT, last_snapshot_id TEXT,"
    " occurrence_count INTEGER);"
    "CREATE TABLE triage_log(id TEXT PRIMARY KEY, defect_id TEXT, from_state TEXT, to_state TEXT,"
    " actor TEXT, comment TEXT, at TEXT);"
    "INSERT INTO snapshot VALUES('old','p','t','c','tc','{}');"
    "INSERT INTO compilation_unit VALUES('cu','old','a.c','c','','','h','[]');"
    "INSERT INTO compilation_unit VALUES('cu2','orphan','b.c','c','','','h','[]');"
    "INSERT INTO defect VALUES('df-1','old','fp','KGM-NUL-001',3,'High','fp','old','old',1);"
    "INSERT INTO defect VALUES('df-2','old','','KGM-NUL-001',2,'Low','new','old','old',1);"
    "INSERT INTO triage_log VALUES('t1','df-1','new','fp','me','why','');";
} // namespace

TEST(R17, OldDatabaseIsMigrated) {
  TempDir t;
  const std::string db = t.path("old.db");
  sql(db, kOldSchema);
  backend::Store s;
  ASSERT_TRUE(s.open(db)) << s.error;
  EXPECT_EQ(sql(db, "PRAGMA user_version"), 2);
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM pragma_foreign_key_check"), 0);
  const auto rows = s.listDefects("old");
  ASSERT_EQ(rows.size(), 2u) << s.error;
  EXPECT_EQ(rows[0].state, "fp");
  EXPECT_EQ(rows[0].fingerprint, "fp");
  EXPECT_EQ(s.listCompilationUnits().size(), 2u);
  EXPECT_EQ(s.listTriageLogs().size(), 1u);
  EXPECT_EQ(s.listSnapshots().size(), 2u); // "old" and the recovered "orphan"

  // Old fingerprints are another scheme: no silent comparison.
  ASSERT_TRUE(backend::createSnapshot(s, snapshot("new"), {})) << s.error;
  const auto diff = backend::compareSnapshots(s, "old", "new");
  EXPECT_NE(diff.error.find("scheme"), std::string::npos) << diff.error;
  s.close();
  ASSERT_TRUE(s.open(db)) << s.error; // opening again is a no-op
  EXPECT_EQ(s.listDefects("old").size(), 2u);
}

TEST(R17, FailedMigrationLeavesTheOldDatabase) {
  TempDir t;
  const std::string db = t.path("broken.db");
  sql(db, kOldSchema);
  sql(db, "CREATE TABLE issue(unrelated INTEGER)"); // makes the v2 copy fail
  backend::Store s;
  EXPECT_FALSE(s.open(db));
  EXPECT_FALSE(s.error.empty());
  EXPECT_EQ(sql(db, "PRAGMA user_version"), 0);
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM defect"), 2);
  EXPECT_EQ(sql(db, "SELECT COUNT(*) FROM sqlite_master WHERE name LIKE '%_v1'"), 0);
}

TEST(R17, NewerDatabaseIsRefusedUntouched) {
  TempDir t;
  const std::string db = t.path("new.db");
  sql(db, "CREATE TABLE snapshot(id TEXT); PRAGMA user_version=3");
  const std::string before = slurp(db);
  backend::Store s;
  EXPECT_FALSE(s.open(db));
  EXPECT_NE(s.error.find("newer"), std::string::npos) << s.error;
  EXPECT_EQ(slurp(db), before);
}
