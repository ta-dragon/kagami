// docs/review/0001 R01 (and the persisted part of R05) — analyze stores a
// snapshot and every command works on it.
#include "review/support.h"

#include "backend/determinism.h"

#include <sqlite3.h>

namespace {

const char* kBug = "int f(void){ int *p=0; return *p; }\n";

std::string quote(const std::string& s) { return "\"" + s + "\""; }

/// Value of the "snapshot: <id>" line.
std::string snapshotOf(const std::string& out) {
  std::smatch m;
  return std::regex_search(out, m, std::regex("snapshot: (\\S+)")) ? m[1].str() : std::string();
}

void expectContains(const std::string& text, const std::string& needle) {
  EXPECT_NE(text.find(needle), std::string::npos) << needle << " not in:\n" << text;
}

/// Restore the working directory (kagami.exe inherits it).
struct Cwd {
  fs::path old = fs::current_path();
  explicit Cwd(const fs::path& to) { fs::current_path(to); }
  ~Cwd() { fs::current_path(old); }
};

} // namespace

TEST(R01, AnalyzePersistsAndEveryCommandSeesTheSnapshot) {
  TempDir t;
  t.write("src/a.c", kBug);
  const std::string db = " --db \"" + t.path("k.db") + "\"";
  const auto a =
      runCli("analyze \"" + t.path("src") + "\" --out \"" + t.path("r.json") + "\"" + db);
  ASSERT_EQ(a.code, 0) << a.out;

  const auto list = runCli("snapshot list" + db);
  EXPECT_NE(list.out.find("snapshots: 1"), std::string::npos) << list.out;
  const auto triage = runCli("triage list" + db);
  EXPECT_NE(triage.out.find("KGM-NUL-001"), std::string::npos) << triage.out;
  const auto rep = runCli("report --format json" + db);
  EXPECT_NE(rep.out.find("KGM-NUL-001"), std::string::npos) << rep.out;
  EXPECT_NE(rep.out.find("a.c"), std::string::npos) << "DB 経由でも位置が残ること: " << rep.out;
}

// T-79a: "analyzed only in part" survives the database, also without a defect.
TEST(R01, TruncatedFunctionsAreNamedByEveryReport) {
  TempDir t;
  std::string src = "int c(void);\nint wide(void) {\n  int s = 0;\n";
  for (int i = 0; i < 12; ++i)
    src += "  int v" + std::to_string(i) + " = 0; if (c()) v" + std::to_string(i) + " = 1;\n";
  for (int i = 0; i < 12; ++i)
    src += "  s += v" + std::to_string(i) + ";\n";
  t.write("src/a.c", src + "  return s;\n}\nint small(void) { return 0; }\n");
  const std::string db = " --db \"" + t.path("k.db") + "\"";
  const auto a =
      runCli("analyze \"" + t.path("src") + "\" --out \"" + t.path("r.json") + "\"" + db);
  ASSERT_EQ(a.code, 0) << a.out;
  expectContains(a.out, "in 1 functions: wide");
  const std::string row = "\"function\": \"wide\"";
  const std::string direct = slurp(t.path("r.json"));
  const auto stored = runCli("report --format json" + db);
  for (const std::string& json : {direct, stored.out}) {
    expectContains(json, row);
    expectContains(json, "\"truncated\": true");
    EXPECT_EQ(json.find("\"small\""), std::string::npos) << json;
  }
}

TEST(R01, UnknownSnapshotIsAnError) {
  TempDir t;
  EXPECT_NE(runCli("report no-such-snapshot --format json --db \"" + t.path("k.db") + "\"").code,
            0);
}

TEST(R01, UnknownIdsExitWith3) {
  TempDir t;
  t.write("src/a.c", kBug);
  const std::string db = " --db " + quote(t.path("k.db"));
  ASSERT_EQ(runCli("analyze " + quote(t.path("src")) + " --snapshot one" + db).code, 0);
  for (const std::string command :
       {"report nope --format json", "snapshot show nope", "snapshot delete nope",
        "snapshot export nope out.json", "diff nope...one", "diff one...nope",
        "triage set nope --state fp", "triage log nope", "serve nope --once"}) {
    const auto r = runCli(command + db);
    EXPECT_EQ(r.code, 3) << command << "\n" << r.out;
  }
  const auto again = runCli("analyze " + quote(t.path("src")) + " --snapshot one" + db);
  EXPECT_EQ(again.code, 3) << again.out;
}

TEST(R01, FullLoopKeepsTheTriageState) {
  TempDir t;
  t.write("src/a.c", kBug);
  const std::string db = " --db " + quote(t.path("k.db"));
  const std::string analyze = "analyze " + quote(t.path("src"));

  const auto first = runCli(analyze + db);
  ASSERT_EQ(first.code, 0) << first.out;
  const std::string base = snapshotOf(first.out);
  EXPECT_TRUE(std::regex_match(base, std::regex("snap-\\d{8}-\\d{6}-[0-9a-f]{4}"))) << first.out;
  expectContains(runCli("snapshot list" + db).out, base);
  const auto report = runCli("report --format json" + db);
  expectContains(report.out, "KGM-NUL-001");

  std::smatch m;
  const std::string rows = runCli("triage list" + db).out;
  ASSERT_TRUE(std::regex_search(rows, m, std::regex("df-[0-9a-f]+\t([0-9a-f]{40})"))) << rows;
  const std::string fingerprint = m[1].str();
  const auto set = runCli("triage set " + fingerprint + " --state fp" + db);
  ASSERT_EQ(set.code, 0) << set.out;

  t.write("src/a.c", std::string("int other(void){ return 1; }\n") + kBug +
                         "int g(void){ int *q=0; return *q; }\n");
  const auto second = runCli(analyze + " --out " + quote(t.path("r2.json")) + db);
  ASSERT_EQ(second.code, 0) << second.out;
  const std::string target = snapshotOf(second.out);
  ASSERT_NE(target, base);

  const auto diff = runCli("diff " + base + "...latest" + db);
  ASSERT_EQ(diff.code, 0) << diff.out;
  expectContains(diff.out, "added: 1");
  expectContains(diff.out, "fixed: 0");
  expectContains(diff.out, "unchanged: 1");
  expectContains(diff.out, "unknown: 0");

  const auto list = runCli("triage list --state fp" + db);
  expectContains(list.out, "defects: 1");
  expectContains(list.out, fingerprint);
  expectContains(runCli("triage list" + db).out, "defects: 2"); // one row per issue

  // The DB report is the direct report, byte for byte.
  const auto latest = runCli("report latest --format json --out " + quote(t.path("db.json")) + db);
  ASSERT_EQ(latest.code, 0) << latest.out;
  EXPECT_EQ(slurp(t.path("db.json")), slurp(t.path("r2.json")));
  expectContains(slurp(t.path("db.json")), "\"state\": \"fp\"");

  backend::Store store;
  ASSERT_TRUE(store.open(t.path("k.db"))) << store.error;
  int carried = 0;
  for (const auto& d : store.listDefects(target)) {
    if (d.fingerprint != fingerprint)
      continue;
    ++carried;
    EXPECT_EQ(d.firstSnapshotId, base);
    EXPECT_EQ(d.lastSnapshotId, target);
    EXPECT_EQ(d.occurrenceCount, 2);
  }
  EXPECT_EQ(carried, 1);
}

TEST(R01, TwoAnalysesOfOneTreeHaveTheSameCanonicalHash) {
  TempDir t;
  t.write("src/a.c", kBug);
  t.write("src/bad.c", "int h(void){ return 0 }\n");
  const std::string cmd = "analyze " + quote(t.path("src")) + " --allow-partial --db " +
                          quote(t.path("k.db")) + " --snapshot ";
  ASSERT_EQ(runCli(cmd + "one").code, 0);
  ASSERT_EQ(runCli(cmd + "two").code, 0);
  backend::Store store;
  ASSERT_TRUE(store.open(t.path("k.db"))) << store.error;
  const auto one = backend::snapshotHash(store, "one");
  EXPECT_FALSE(one.hash.empty()) << one.error;
  EXPECT_EQ(one.hash, backend::snapshotHash(store, "two").hash);
  const auto units = store.listCompilationUnits("one");
  ASSERT_EQ(units.size(), 2u);
  EXPECT_FALSE(units[0].contentHash.empty());
}

TEST(R01, FailedTuIsUnknownNotFixed) {
  TempDir t;
  t.write("src/a.c", kBug);
  t.write("src/h.h", "static int in_header(void){ int *p=0; return *p; }\n");
  t.write("src/b.c", "#include \"h.h\"\nint b(void){ return in_header(); }\n");
  t.write("src/c.c", "#include \"h.h\"\nint c(void){ return in_header(); }\n");
  t.write("src/d.c", "int d(void){ int *p=0; return *p; }\n");
  const std::string db = " --db " + quote(t.path("k.db"));
  const std::string analyze = "analyze " + quote(t.path("src")) + " --allow-partial" + db;
  ASSERT_EQ(runCli(analyze + " --snapshot base").code, 0);

  // a.c breaks, one includer of the now clean header breaks, d.c is fixed.
  t.write("src/a.c", "#include \"no_such_header.h\"\n");
  t.write("src/h.h", "static int in_header(void){ return 0; }\n");
  t.write("src/c.c", "#include \"h.h\"\n#include \"no_such_header.h\"\n");
  t.write("src/d.c", "int d(void){ return 0; }\n");
  const auto second = runCli(analyze + " --snapshot target");
  ASSERT_EQ(second.code, 0) << second.out;

  const auto diff = runCli("diff base...target" + db);
  ASSERT_EQ(diff.code, 0) << diff.out;
  {
    // By file: a header defect is reported once or once per including TU.
    backend::Store store;
    ASSERT_TRUE(store.open(t.path("k.db"))) << store.error;
    const auto compared = backend::compareSnapshots(store, "base", "target");
    std::set<std::string> fixed, unknown;
    for (const auto& d : compared.fixed)
      fixed.insert(d.location.file);
    for (const auto& d : compared.unknown)
      unknown.insert(d.location.file);
    EXPECT_EQ(fixed, std::set<std::string>{"d.c"}) << diff.out;
    EXPECT_EQ(unknown, (std::set<std::string>{"a.c", "h.h"})) << diff.out;
  }
  const auto json = runCli("diff base...target --format json" + db);
  expectContains(json.out, "\"unknown\":[{");

  const auto report = runCli("report target --format json" + db);
  expectContains(report.out, "no_such_header.h");
  expectContains(report.out, "\"status\": \"partial\"");
}

TEST(R01, InjectedSaveFailureLeavesNoSnapshot) {
  TempDir t;
  t.write("src/a.c", kBug);
  const std::string db = " --db " + quote(t.path("k.db"));
  const std::string analyze = "analyze " + quote(t.path("src")) + db;
  ASSERT_EQ(runCli(analyze + " --snapshot good").code, 0);

  sqlite3* raw = nullptr;
  ASSERT_EQ(sqlite3_open(t.path("k.db").c_str(), &raw), SQLITE_OK);
  ASSERT_EQ(sqlite3_exec(raw,
                         "CREATE TRIGGER boom BEFORE INSERT ON defect_event "
                         "BEGIN SELECT RAISE(ABORT,'injected failure'); END",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  sqlite3_close(raw);

  const auto r = runCli(analyze + " --snapshot bad --gate-max-defects 0");
  EXPECT_EQ(r.code, 2) << r.out;
  expectContains(r.out, "injected failure");
  EXPECT_EQ(r.out.find("snapshot: bad"), std::string::npos) << r.out;
  backend::Store store;
  ASSERT_TRUE(store.open(t.path("k.db"))) << store.error;
  ASSERT_EQ(store.listSnapshots().size(), 1u);
  EXPECT_TRUE(store.listCompilationUnits("bad").empty());
  EXPECT_TRUE(store.listResults("bad").empty());
  EXPECT_TRUE(store.listDefects("bad").empty());
}

TEST(R01, DefaultDatabaseLocation) {
  TempDir t;
  t.write("proj/a.c", kBug);
  t.write("proj/sub/b.c", "int b(void){ return 0; }\n");
  // A source hidden in .kagami/ must never be analyzed or hashed.
  t.write("proj/.kagami/hidden.c", "int h(void){ int *p=0; return *p; }\n");
  const std::string project = quote(t.path("proj"));

  const auto a = runCli("analyze " + project);
  ASSERT_EQ(a.code, 0) << a.out;
  EXPECT_TRUE(fs::exists(t.root / "proj/.kagami/kagami.db"));
  expectContains(a.out, "1 defects reported");
  expectContains(runCli("snapshot list --project " + project).out, "snapshots: 1");
  {
    Cwd cwd(t.root / "proj/sub"); // nearest ancestor with .kagami/
    expectContains(runCli("snapshot list").out, "snapshots: 1");
    expectContains(runCli("report --format json").out, "KGM-NUL-001");
    expectContains(runCli("serve --once --port 0 --request-path /api/snapshots").out, "snap-");
  }
  {
    fs::create_directories(t.root / "empty");
    Cwd cwd(t.root / "empty");
    for (const std::string command :
         {"report", "snapshot list", "diff a...b", "triage list", "serve --once"}) {
      const auto r = runCli(command + " --project " + quote(t.path("empty")));
      EXPECT_EQ(r.code, 3) << command << "\n" << r.out;
      expectContains(r.out, "no database");
    }
    EXPECT_FALSE(fs::exists(t.root / "empty/.kagami"));
  }
  const auto noStore = runCli("analyze " + quote(t.path("proj/sub")) + " --no-store --out " +
                              quote(t.path("o.json")));
  EXPECT_EQ(noStore.code, 0) << noStore.out;
  EXPECT_FALSE(fs::exists(t.root / "proj/sub/.kagami"));
  EXPECT_EQ(runCli("analyze " + quote(t.path("proj/sub")) + " --no-store").code, 3);
}

TEST(R01, RulesSetPersistsAndAnalyzeHonoursIt) {
  TempDir t;
  t.write("a.c", kBug);
  const std::string project = " --project " + quote(t.root.generic_string());
  const auto set = runCli("rules set KGM-NUL-001 --enabled=false" + project);
  ASSERT_EQ(set.code, 0) << set.out;
  expectContains(runCli("rules show KGM-NUL-001" + project).out, "off");
  const auto a = runCli("analyze " + quote(t.root.generic_string()));
  ASSERT_EQ(a.code, 0) << a.out;
  EXPECT_EQ(runCli("report --format json" + project).out.find("KGM-NUL-001"), std::string::npos);
  EXPECT_EQ(runCli("rules set KGM-NUL-001 --enabled=false --db :memory:").code, 3);
}

TEST(R01, SharedHeaderDefectIsStoredOnceWithItsTus) {
  TempDir t;
  t.write("src/h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("src/a.c", "#include \"h.h\"\nint a(void){ return bad(); }\n");
  t.write("src/b.c", "#include \"h.h\"\nint b(void){ return bad(); }\n");
  const std::string db = " --db " + quote(t.path("k.db"));
  const std::string analyze = "analyze " + quote(t.path("src")) + db;
  ASSERT_EQ(runCli(analyze + " --snapshot one").code, 0);
  ASSERT_EQ(runCli(analyze + " --snapshot two --out " + quote(t.path("r.json"))).code, 0);

  ASSERT_EQ(runCli("report two --format json --out " + quote(t.path("db.json")) + db).code, 0);
  const std::string json = slurp(t.path("db.json"));
  EXPECT_EQ(json, slurp(t.path("r.json")));
  EXPECT_TRUE(
      std::regex_search(json, std::regex("\"occurrenceTus\":\\s*\\[\"a\\.c\",\\s*\"b\\.c\"")))
      << json;
  backend::Store store;
  ASSERT_TRUE(store.open(t.path("k.db"))) << store.error;
  const auto rows = store.listDefects("two");
  ASSERT_FALSE(rows.empty());
  for (const auto& d : rows)
    EXPECT_EQ(d.occurrenceCount, 2) << "snapshots, not translation units";
}

TEST(R01, HeaderFilterShapesOnlyTheReport) {
  TempDir t;
  t.write("src/h.h", "static inline int bad(void){ int *p=0; return *p; }\n");
  t.write("src/a.c", "#include \"h.h\"\nint a(void){ return bad(); }\n");
  const std::string db = " --db " + quote(t.path("k.db"));
  const auto r = runCli("analyze " + quote(t.path("src")) + " --header-filter nothing --out " +
                        quote(t.path("r.json")) + db);
  ASSERT_EQ(r.code, 0) << r.out;
  EXPECT_EQ(slurp(t.path("r.json")), "[]");
  expectContains(runCli("report --format json" + db).out, "KGM-NUL-001");
}
