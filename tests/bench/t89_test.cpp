// T-89: calls and globals are resolved across the files of one analysis.
#include "review/support.h"

#include "backend/parallel.h"

namespace {

using Files = std::vector<std::pair<std::string, std::string>>;

#define NUL "FORWARD_NULL|DEREF_AFTER_NULL|NULL_RETURNS"
#define LIBC                                                                                       \
  "extern void* malloc(unsigned long long); extern void free(void*);\n" // no headers needed

backend::ParallelResult analyzeProject(const TempDir& tmp, const Files& files, unsigned jobs = 1,
                                       size_t cache = 500'000, bool link = true) {
  for (const auto& [name, text] : files)
    tmp.write(name, text);
  analysis::CheckerRegistry registry;
  EXPECT_TRUE(cli::registerDefaultCheckers(registry));
  backend::ParallelOptions options;
  options.dir = tmp.root.generic_string();
  options.jobs = jobs;
  options.link = link;
  options.linkCacheNodes = cache;
  return backend::parallelAnalyzeDir(options, registry);
}

/// "CHECKER file:line function" of every defect, sorted.
std::vector<std::string> found(const backend::ParallelResult& result,
                               const std::string& checkers = "") {
  std::vector<std::string> out;
  for (const auto& r : result.results) {
    for (const auto& d : r.defects) {
      if (!checkers.empty() &&
          ("|" + checkers + "|").find("|" + d.checker.name + "|") == std::string::npos)
        continue;
      out.push_back(d.checker.name + " " + fs::path(d.location.file).filename().string() + ":" +
                    std::to_string(d.location.line) + " " + d.function);
    }
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string lines(const std::vector<std::string>& all) {
  std::string out;
  for (const std::string& line : all)
    out += "  " + line + "\n";
  return out.empty() ? "  (none)\n" : out;
}

struct Project {
  const char* name;
  const char* checkers;
  bool expected;
  Files files;
};
void PrintTo(const Project& p, std::ostream* os) { *os << p.name; }

class Link : public ::testing::TestWithParam<Project> {};

TEST_P(Link, TruthTable) {
  const Project& p = GetParam();
  TempDir tmp;
  const auto result = analyzeProject(tmp, p.files);
  ASSERT_TRUE(result.error.empty()) << result.error;
  ASSERT_TRUE(result.incompleteTus.empty())
      << result.incompleteTus.front().diagnostics.front().message;
  const auto hits = found(result, p.checkers);
  EXPECT_EQ(!hits.empty(), p.expected) << lines(found(result));
}

const Project kProjects[] = {
    // --- values go into and come out of another file ---
    {"null_argument",
     NUL,
     true,
     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
      {"b.c", "void sink(int *p){ *p = 1; }"}}},
    {"null_argument_guarded",
     NUL,
     false,
     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
      {"b.c", "void sink(int *p){ if (p) *p = 1; }"}}},
    {"null_returned",
     NUL,
     true,
     {{"a.c", "int *none(void);\nint main(void){ return *none(); }"},
      {"b.c", "int *none(void){ return 0; }"}}},
    {"address_returned",
     NUL,
     false,
     {{"a.c", "int *some(void);\nint main(void){ return *some(); }"},
      {"b.c", "static int v;\nint *some(void){ return &v; }"}}},
    {"through_two_files",
     NUL,
     true,
     {{"a.c", "void first(int *p);\nint main(void){ first(0); return 0; }"},
      {"b.c", "void second(int *p);\nvoid first(int *p){ second(p); }"},
      {"c.c", "void second(int *p){ *p = 1; }"}}},
    {"through_two_files_guarded",
     NUL,
     false,
     {{"a.c", "void first(int *p);\nint main(void){ first(0); return 0; }"},
      {"b.c", "void second(int *p);\nvoid first(int *p){ second(p); }"},
      {"c.c", "void second(int *p){ if (p) *p = 1; }"}}},
    {"helper_static_in_the_other_file",
     "DIV_BY_ZERO",
     true,
     {{"a.c", "int table(void);\nint main(void){ return 10 / table(); }"},
      {"b.c", "static int zero = 0;\nstatic int get(void){ return zero; }\n"
              "int table(void){ return get(); }"}}},
    {"helper_static_nonzero",
     "DIV_BY_ZERO",
     false,
     {{"a.c", "int table(void);\nint main(void){ return 10 / table(); }"},
      {"b.c", "static int two = 2;\nstatic int get(void){ return two; }\n"
              "int table(void){ return get(); }"}}},
    {"function_pointer",
     NUL,
     true,
     {{"a.c", "void sink(int *p);\nint main(void){ void (*f)(int *) = sink; f(0); return 0; }"},
      {"b.c", "void sink(int *p){ *p = 1; }"}}},
    {"record_by_value",
     "DIV_BY_ZERO",
     true,
     {{"a.c", "struct S { int n, d; };\nint ratio(struct S s);\n"
              "int main(void){ struct S s; s.n = 1; s.d = 0; return ratio(s); }"},
      {"b.c", "struct S { int n, d; };\nint ratio(struct S s){ return s.n / s.d; }"}}},
    {"field_cleared_elsewhere",
     NUL,
     true,
     {{"a.c", "struct S { int *d; };\nvoid clear(struct S *s);\nstatic int v;\n"
              "int main(void){ struct S s; s.d = &v; clear(&s); return *s.d; }"},
      {"b.c", "struct S { int *d; };\nvoid clear(struct S *s){ s->d = 0; }"}}},
    {"field_set_elsewhere",
     NUL,
     false,
     {{"a.c", "struct S { int *d; };\nvoid set(struct S *s);\n"
              "int main(void){ struct S s; s.d = 0; set(&s); return *s.d; }"},
      {"b.c", "struct S { int *d; };\nstatic int v;\nvoid set(struct S *s){ s->d = &v; }"}}},
    {"data_through_a_global",
     NUL,
     true,
     {{"a.c", "int *shared;\nvoid use_it(void);\n"
              "int main(void){ shared = 0; use_it(); return 0; }"},
      {"b.c", "extern int *shared;\nvoid use_it(void){ *shared = 1; }"}}},
    {"data_through_a_global_set",
     NUL,
     false,
     {{"a.c", "int *shared;\nvoid use_it(void);\nstatic int v;\n"
              "int main(void){ shared = &v; use_it(); return 0; }"},
      {"b.c", "extern int *shared;\nvoid use_it(void){ *shared = 1; }"}}},
    // --- allocation and release ---
    {"released_elsewhere",
     "USE_AFTER_FREE",
     true,
     {{"a.c", LIBC "void drop(int *p);\nint main(void){ int *p = malloc(4); if (!p) return 0;\n"
                   "drop(p); *p = 1; return 0; }"},
      {"b.c", LIBC "void drop(int *p){ free(p); }"}}},
    {"released_elsewhere_once",
     "USE_AFTER_FREE|DOUBLE_FREE|LEAK",
     false,
     {{"a.c", LIBC "void drop(int *p);\nint main(void){ int *p = malloc(4); if (!p) return 0;\n"
                   "*p = 1; drop(p); return 0; }"},
      {"b.c", LIBC "void drop(int *p){ free(p); }"}}},
    {"allocation_from_elsewhere_leaked",
     "LEAK",
     true,
     {{"a.c", "int *make(void);\nvoid f(void){ int *p = make(); if (p) *p = 1; }\n"
              "int main(void){ f(); return 0; }"},
      {"b.c", LIBC "int *make(void){ return malloc(4); }"}}},
    {"allocation_from_elsewhere_freed",
     "LEAK",
     false,
     {{"a.c", LIBC "int *make(void);\nvoid f(void){ int *p = make(); free(p); }\n"
                   "int main(void){ f(); return 0; }"},
      {"b.c", LIBC "int *make(void){ return malloc(4); }"}}},
    {"kept_elsewhere",
     "LEAK",
     false,
     {{"a.c", LIBC "void keep(int *p);\nint main(void){ int *p = malloc(4); keep(p); return 0; }"},
      {"b.c",
       "static int *kept;\nvoid keep(int *p){ kept = p; }\nint *get(void){ return kept; }"}}},
    // --- a parameter declared as an array is the pointer it was given ---
    {"array_parameter_releases",
     "LEAK",
     false,
     {{"a.c", LIBC "void drop(int *all[]);\n"
                   "int main(void){ int *all[3]; all[1] = malloc(4); drop(all); return 0; }"},
      {"b.c", LIBC "void drop(int *all[]){ free(all[1]); }"}}},
    {"array_parameter_keeps",
     "LEAK",
     true,
     {{"a.c", LIBC "void look(int *all[]);\n"
                   "int main(void){ int *all[3]; all[1] = malloc(4); look(all); return 0; }"},
      {"b.c", "void look(int *all[]){ if (all[1]) *all[1] = 0; }"}}},
    {"array_parameter_element_null",
     NUL,
     true,
     {{"a.c", "void put(int *all[]);\n"
              "int main(void){ int *all[3]; all[1] = 0; put(all); return 0; }"},
      {"b.c", "void put(int *all[]){ *all[1] = 1; }"}}},
    // --- input, from where it is read to where it is used ---
    {"input_returned_elsewhere",
     "COMMAND_INJECTION",
     true,
     {{"a.c", "extern int system(const char *); char *fetch(void);\n"
              "int main(void){ char *c = fetch(); if (c) system(c); return 0; }"},
      {"b.c", "extern char *getenv(const char *);\nchar *fetch(void){ return getenv(\"X\"); }"}}},
    {"text_returned_elsewhere",
     "COMMAND_INJECTION",
     false,
     {{"a.c", "extern int system(const char *); char *fetch(void);\n"
              "int main(void){ char *c = fetch(); if (c) system(c); return 0; }"},
      {"b.c", "static char ls[] = \"ls\";\nchar *fetch(void){ return ls; }"}}},
    {"input_used_elsewhere",
     "COMMAND_INJECTION",
     true,
     {{"a.c", "extern char *getenv(const char *); void run(char *c);\n"
              "int main(void){ run(getenv(\"X\")); return 0; }"},
      {"b.c", "extern int system(const char *);\nvoid run(char *c){ if (c) system(c); }"}}},
    {"method_of_a_stream_elsewhere",
     "PATH_TRAVERSAL",
     true,
     {{"io.h", "namespace std { struct ifstream { ifstream(); void open(const char *); }; }\n"
               "void load(const char *path);"},
      {"a.cpp", "#include \"io.h\"\nextern \"C\" char *getenv(const char *);\n"
                "int main(){ load(getenv(\"X\")); }"},
      {"b.cpp", "#include \"io.h\"\nvoid load(const char *path){ std::ifstream f; "
                "f.open(path); }"}}},
    // --- globals of the whole program ---
    {"const_global",
     "DIV_BY_ZERO",
     true,
     {{"a.c", "extern const int limit;\nint main(void){ return 1 / limit; }"},
      {"b.c", "const int limit = 0;"}}},
    {"const_global_nonzero",
     "DIV_BY_ZERO",
     false,
     {{"a.c", "extern const int limit;\nint main(void){ return 1 / limit; }"},
      {"b.c", "const int limit = 4;"}}},
    {"global_nothing_writes",
     "DIV_BY_ZERO",
     true,
     {{"a.c", "extern int divisor;\nint main(void){ return 1 / divisor; }"},
      {"b.c", "int divisor = 0;"}}},
    {"global_written_in_a_third_file",
     "DIV_BY_ZERO",
     false,
     {{"a.c", "extern int divisor;\nint main(void){ return 1 / divisor; }"},
      {"b.c", "int divisor = 0;"},
      {"c.c", "extern int divisor;\nvoid set(void){ divisor = 3; }"}}},
    {"global_aliased_in_a_third_file",
     "DIV_BY_ZERO",
     false,
     {{"a.c", "extern int divisor;\nint main(void){ return 1 / divisor; }"},
      {"b.c", "int divisor = 0;"},
      {"c.c", "extern int divisor;\nint *where(void){ return &divisor; }"}}},
    {"global_of_a_library",
     "DIV_BY_ZERO",
     false, // no main: a user may write it
     {{"a.c", "extern int divisor;\nint ratio(void){ return 1 / divisor; }"},
      {"b.c", "int divisor = 0;"}}},
    // --- which definition is meant ---
    {"two_different_definitions",
     NUL,
     false,
     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
      {"b.c", "void sink(int *p){ *p = 1; }"},
      {"c.c", "void sink(int *p){ *p = 2; }"}}},
    {"one_definition_in_two_units",
     NUL,
     true,
     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
      {"b.c", "void sink(int *p){ *p = 1; }"},
      {"t.c", "#include \"b.c\"\n"}}},
    {"signature_decides",
     NUL,
     true,
     {{"a.c", "void put(int *p);\nint main(void){ put(0); return 0; }"},
      {"b.c", "void put(int *p){ *p = 1; }"},
      {"c.c", "void put(char *p, int n){ if (p) p[0] = (char)n; }"}}},
    {"static_is_not_offered",
     NUL,
     false,
     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
      {"b.c", "static void sink(int *p){ *p = 1; }\nvoid other(void){ int v; sink(&v); }"}}},
    // --- C++ ---
    {"method_elsewhere",
     NUL,
     true,
     {{"box.h", "struct Box { int *p; void clear(); int get(); };"},
      {"a.cpp", "#include \"box.h\"\nint main(){ int v = 0; Box b; b.p = &v; b.clear();\n"
                "return *b.p; }"},
      {"b.cpp", "#include \"box.h\"\nvoid Box::clear(){ p = nullptr; }"}}},
    {"method_elsewhere_sets",
     NUL,
     false,
     {{"box.h", "struct Box { int *p; void set(); };"},
      {"a.cpp", "#include \"box.h\"\nint main(){ Box b; b.p = nullptr; b.set(); return *b.p; }"},
      {"b.cpp", "#include \"box.h\"\nstatic int v;\nvoid Box::set(){ p = &v; }"}}},
    {"overload_by_mangled_name",
     "DIV_BY_ZERO",
     true,
     {{"a.cpp", "namespace n { int ratio(int d); }\nint main(){ return n::ratio(0); }"},
      {"b.cpp", "namespace n {\nint ratio(double d){ return static_cast<int>(d); }\n"
                "int ratio(int d){ return 100 / d; }\n}"}}},
    {"anonymous_namespace_is_not_offered",
     "DIV_BY_ZERO",
     false,
     {{"a.cpp", "int ratio(int d);\nint main(){ return ratio(0); }"},
      {"b.cpp", "namespace { int ratio(int d){ return 100 / d; } }\n"
                "int other(){ return ratio(1); }"}}},
};

INSTANTIATE_TEST_SUITE_P(T89, Link, ::testing::ValuesIn(kProjects),
                         [](const auto& info) { return std::string(info.param.name); });

/// Both files and their lines appear in the trace of a defect that crosses them.
TEST(T89, TraceNamesTheFiles) {
  TempDir tmp;
  tmp.write("a.c", "void sink(int *p);\nint main(void){\n  sink(0);\n  return 0;\n}\n");
  tmp.write("b.c", "void sink(int *p){\n  *p = 1;\n}\n");
  const std::string root = "\"" + tmp.root.generic_string() + "\"";
  for (const char* format : {"json", "sarif", "html"}) {
    const std::string out = tmp.path(std::string("report.") + format);
    const CliRun run = runCli("analyze " + root + " --out \"" + out + "\" --format " + format);
    ASSERT_EQ(run.code, 0) << run.out;
    const std::string report = slurp(out);
    EXPECT_NE(report.find("a.c"), std::string::npos) << format;
    EXPECT_NE(report.find("b.c"), std::string::npos) << format;
  }
  const std::string json = slurp(tmp.path("report.json"));
  EXPECT_TRUE(std::regex_search(json, std::regex("\"a\\.c:3\""))) << json; // the call
  EXPECT_TRUE(std::regex_search(json, std::regex("\"b\\.c:2\""))) << json; // the sink
}

/// The database, which the dashboard shows, keeps the files of the events.
TEST(T89, SnapshotKeepsTheFiles) {
  TempDir tmp;
  tmp.write("a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }\n");
  tmp.write("b.c", "void sink(int *p){ *p = 1; }\n");
  const std::string db = tmp.path("k.db");
  const CliRun run = runCli("analyze \"" + tmp.root.generic_string() + "\" --db \"" + db +
                            "\" --out \"" + tmp.path("r.json") + "\"");
  ASSERT_EQ(run.code, 0) << run.out;
  backend::Store store;
  ASSERT_TRUE(store.open(db)) << store.error;
  const auto defects = store.listDefects(store.latestSnapshotId());
  ASSERT_EQ(defects.size(), 1u);
  EXPECT_EQ(fs::path(defects[0].location.file).filename(), "b.c");
  EXPECT_EQ(defects[0].function, "sink");
  std::set<std::string> files;
  for (const auto& event : defects[0].events)
    files.insert(fs::path(event.loc.file).filename().string());
  EXPECT_TRUE(files.count("a.c"));
  EXPECT_TRUE(files.count("b.c"));
}

/// The sink's file and function hold the defect, once, however many see it.
TEST(T89, ReportedOnceAtTheSink) {
  TempDir tmp;
  const auto result =
      analyzeProject(tmp, {{"a.c", "int broken(void);\nint main(void){ return broken(); }"},
                           {"b.c", "int broken(void){ int *p = 0; return *p; }"},
                           {"c.c", "int broken(void);\nint other(void){ return broken(); }"}});
  EXPECT_EQ(found(result, NUL), std::vector<std::string>{"FORWARD_NULL b.c:1 broken"})
      << lines(found(result));
}

TEST(T89, TwoCallersOneReport) {
  TempDir tmp;
  const auto result =
      analyzeProject(tmp, {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
                           {"b.c", "void sink(int *p){ *p = 1; }"},
                           {"c.c", "void sink(int *p);\nvoid other(void){ sink(0); }"}});
  ASSERT_EQ(found(result, NUL).size(), 1u) << lines(found(result));
  for (const auto& r : result.results) {
    for (const auto& d : r.defects) {
      EXPECT_EQ(r.function, "sink");
      EXPECT_EQ(d.occurrenceTus.size(), 2u);
    }
  }
}

Files mixed() {
  Files files = {
      {"a.c", LIBC "int *make(void); void drop(int *p); int *none(void); extern int divisor;\n"
                   "int main(void){ int *p = make(); drop(p); drop(p); return *none(); }\n"
                   "int ratio(void){ return 1 / divisor; }"},
      {"b.c", LIBC "int divisor = 0;\nint *make(void){ return malloc(4); }\n"
                   "void drop(int *p){ free(p); }\nstatic int *zip(void){ return 0; }\n"
                   "int *none(void){ return zip(); }"},
  };
  for (int i = 0; i < 6; ++i) {
    const std::string n = std::to_string(i);
    files.push_back({"u" + n + ".c", "void sink" + n + "(int *p){ *p = " + n + "; }\n"});
    files.push_back({"v" + n + ".c", "void sink" + n + "(int *p);\nvoid use" + n + "(void){ sink" +
                                         n + "(0); }\n"});
  }
  return files;
}

std::string everything(const backend::ParallelResult& result, const fs::path& root) {
  std::string out;
  for (const auto& r : result.results) {
    out += r.function + " " + r.file + "\n";
    for (const auto& d : r.defects) {
      out += analysis::defectToJson(d);
      for (const auto& tu : d.occurrenceTus)
        out += " " + tu;
    }
  }
  // The same project in another directory is the same project.
  std::string escaped; // a Windows path inside JSON
  for (const char c : root.string())
    escaped += c == '\\' ? std::string("\\\\") : std::string(1, c);
  for (const std::string& dir : {escaped, root.generic_string(), root.string()}) {
    for (size_t at; (at = out.find(dir)) != std::string::npos;)
      out.replace(at, dir.size(), "ROOT");
  }
  return out;
}

TEST(T89, SameResultWhateverTheJobsAndTheCache) {
  std::vector<std::string> runs;
  for (const auto& [jobs, cache] :
       std::vector<std::pair<unsigned, size_t>>{{1, 500'000}, {4, 500'000}, {4, 0}, {3, 40}}) {
    TempDir tmp;
    const auto result = analyzeProject(tmp, mixed(), jobs, cache);
    ASSERT_TRUE(result.error.empty()) << result.error;
    EXPECT_GE(found(result).size(), 9u) << lines(found(result));
    runs.push_back(everything(result, tmp.root));
  }
  for (size_t i = 1; i < runs.size(); ++i)
    EXPECT_EQ(runs[0], runs[i]) << i;
}

TEST(T89, FileNamesDoNotDecide) {
  const auto findings = [](const char* caller, const char* callee) {
    TempDir tmp;
    const auto result =
        analyzeProject(tmp, {{caller, "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
                             {callee, "void sink(int *p){ *p = 1; }"}});
    return found(result).size();
  };
  EXPECT_EQ(findings("a.c", "b.c"), findings("z.c", "b.c"));
  EXPECT_EQ(findings("a.c", "b.c"), 1u);
}

TEST(T89, NothingCrossesWhenLinkingIsOff) {
  TempDir tmp;
  const auto result =
      analyzeProject(tmp,
                     {{"a.c", "void sink(int *p);\nint main(void){ sink(0); return 0; }"},
                      {"b.c", "void sink(int *p){ *p = 1; }"}},
                     1, 0, false);
  EXPECT_TRUE(found(result, NUL).empty()) << lines(found(result));
}

/// A's result changes when B does: it is listed as work, and a new analysis
/// shows it.
TEST(T89, IncrementalFollowsDependencies) {
  TempDir tmp;
  tmp.write("p/a.c", "int *none(void);\nint main(void){ return *none(); }\n");
  tmp.write("p/b.c", "int *none(void){ return 0; }\n");
  tmp.write("p/c.c", "int unrelated(void){ return 1; }\n");
  const std::string project = "\"" + tmp.path("p") + "\"";
  const std::string db = tmp.path("k.db");
  const auto analyze = [&](const std::string& id) {
    const CliRun run = runCli("analyze " + project + " --db \"" + db + "\" --snapshot " + id +
                              " --out \"" + tmp.path(id + ".json") + "\"");
    ASSERT_EQ(run.code, 0) << run.out;
  };
  backend::IncrementalOptions options;
  options.dir = tmp.path("p");
  const auto scan = [&] {
    backend::Store store;
    EXPECT_TRUE(store.open(db)) << store.error;
    auto result = backend::incrementalScan(store, options);
    EXPECT_TRUE(result.error.empty()) << result.error;
    return result;
  };
  analyze("first");
  EXPECT_EQ(scan().changed.size(), 3u);
  EXPECT_TRUE(scan().changed.empty());

  tmp.write("p/b.c", "static int v;\nint *none(void){ return &v; }\n");
  EXPECT_EQ(scan().changed, (std::vector<std::string>{"a.c", "b.c"}));
  analyze("second");
  EXPECT_NE(slurp(tmp.path("first.json")).find("NULL_RETURNS"), std::string::npos);
  EXPECT_EQ(slurp(tmp.path("second.json")).find("NULL_RETURNS"), std::string::npos);

  tmp.write("p/c.c", "int unrelated(void){ return 2; }\n");
  EXPECT_EQ(scan().changed, std::vector<std::string>{"c.c"});
  tmp.write("p/d.c", "int added(void){ return 0; }\n");
  EXPECT_EQ(scan().changed.size(), 4u); // a new unit may give a name a meaning
}

} // namespace
