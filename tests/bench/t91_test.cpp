// T-91 — taint tracking: where data enters, where it must not arrive, and what
// a path must have checked in between. Every detection has its corrected form.
#include "review/support.h"

namespace {

// Declarations instead of system headers: the same text on every host.
const char* const kPrelude = R"(
typedef __SIZE_TYPE__ size_t;
typedef __WCHAR_TYPE__ wchar_t;
typedef struct FILE FILE;
typedef struct sqlite3 sqlite3;
typedef struct LDAP LDAP;
extern FILE *stdin;
int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int sprintf(char *, const char *, ...);
int snprintf(char *, size_t, const char *, ...);
int scanf(const char *, ...);
int fscanf(FILE *, const char *, ...);
int sscanf(const char *, const char *, ...);
char *fgets(char *, int, FILE *);
int getchar(void);
size_t fread(void *, size_t, size_t, FILE *);
long read(int, void *, size_t);
long getline(char **, size_t *, FILE *);
long recv(int, void *, size_t, int);
char *getenv(const char *);
int rand(void);
int atoi(const char *);
double atof(const char *);
double fabs(double);
int abs(int);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strstr(const char *, const char *);
char *strcpy(char *, const char *);
char *strncpy(char *, const char *, size_t);
char *strcat(char *, const char *);
char *strdup(const char *);
char *strtok(char *, const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
void *malloc(size_t);
void free(void *);
int isalnum(int);
int toupper(int);
int system(const char *);
FILE *popen(const char *, const char *);
int execl(const char *, const char *, ...);
FILE *fopen(const char *, const char *);
int fclose(FILE *);
int unlink(const char *);
char *realpath(const char *, char *);
void *dlopen(const char *, int);
int putenv(char *);
int sethostname(const char *, size_t);
unsigned sleep(unsigned);
int sqlite3_exec(sqlite3 *, const char *, void *, void *, char **);
int ldap_search_s(LDAP *, const char *, int, const char *, char **, int, void **);
void log_line(const char *);
void change(char *);
)";

std::vector<analysis::Defect> analyzeC(const std::string& body) {
  return analyzeSource(kPrelude + body);
}

int count(const std::vector<analysis::Defect>& ds, const std::string& checker,
          const std::string& function = "") {
  int n = 0;
  for (const auto& d : ds)
    n += d.checker.name == checker && (function.empty() || d.function == function);
  return n;
}

/// `bad` must be reported by `checker`, `good` must not.
void both(const std::string& checker, const std::string& code) {
  const auto ds = analyzeC(code);
  EXPECT_GE(count(ds, checker, "bad"), 1) << checker << "\n" << code << describe(ds);
  EXPECT_EQ(count(ds, checker, "good"), 0) << checker << "\n" << code << describe(ds);
}

} // namespace

// --- Sources -----------------------------------------------------------------

TEST(T91Source, Environment) {
  both("COMMAND_INJECTION", "void bad(void) { char *c = getenv(\"CMD\"); if (c) system(c); }\n"
                            "void good(void) { char *c = getenv(\"HOME\"); if (c) system(c); }\n");
}

TEST(T91Source, Stdin) {
  both("COMMAND_INJECTION",
       "void bad(void) { char b[64]; if (fgets(b, sizeof b, stdin)) system(b); }\n"
       "void good(void) { char b[64] = \"ls\"; system(b); }\n");
}

TEST(T91Source, Getline) {
  both("COMMAND_INJECTION",
       "void bad(void) { char *line = 0; size_t n = 0; if (getline(&line, &n, stdin) > 0) "
       "system(line); free(line); }\n"
       "void good(void) { char *line = strdup(\"ls\"); if (line) system(line); free(line); }\n");
}

TEST(T91Source, Socket) {
  both("COMMAND_INJECTION",
       "void bad(int s) { char b[64]; long n = recv(s, b, 63, 0); if (n > 0) { b[n] = 0; "
       "system(b); } }\n"
       "void good(int s) { char b[64] = \"ls\"; recv(s, b + 32, 0, 0); memset(b, 0, sizeof b); "
       "system(b); }\n");
}

TEST(T91Source, ScanAndSscanf) {
  both("COMMAND_INJECTION",
       "void bad(void) { char b[64]; char w[64]; if (fgets(b, 64, stdin)) "
       "{ sscanf(b, \"%63s\", w); system(w); } }\n"
       "void good(void) { char w[64]; sscanf(\"ls -l\", \"%63s\", w); system(w); }\n");
}

TEST(T91Source, CommandLine) {
  const auto ds = analyzeC("int main(int argc, char **argv) { char b[16]; "
                           "if (argc > 1) strcpy(b, argv[1]); return b[0]; }\n");
  EXPECT_GE(count(ds, "UNTRUSTED_COPY"), 1) << describe(ds);
  const auto array = analyzeC("int main(int argc, char *argv[]) { char b[16]; "
                              "if (argc > 1) strcpy(b, argv[1]); return b[0]; }\n");
  EXPECT_GE(count(array, "UNTRUSTED_COPY"), 1) << describe(array);
  // The same parameters in any other function are not input.
  const auto other =
      analyzeC("int f(int argc, char **argv) { char b[16]; "
               "if (argc > 1) strcpy(b, argv[1]); system(argv[1]); return b[0]; }\n");
  EXPECT_EQ(count(other, "UNTRUSTED_COPY") + count(other, "COMMAND_INJECTION"), 0)
      << describe(other);
}

TEST(T91Source, OrdinaryParametersAreNotTainted) {
  const auto ds =
      analyzeC("void f(char *c, const char *p, int n, sqlite3 *db) { char b[8]; int a[8];\n"
               "  system(c); fopen(p, \"r\"); sqlite3_exec(db, c, 0, 0, 0); strcpy(b, p);\n"
               "  a[n & 7] = 0; free(malloc(n)); for (int i = 0; i < n; i++) b[0] = a[0] + n; }\n");
  for (const auto& d : ds)
    EXPECT_NE(d.checker.id.substr(0, 7), "KGM-TNT") << describe(ds);
}

// --- Propagation -------------------------------------------------------------

TEST(T91Propagation, ConcatenationAndCopies) {
  both("COMMAND_INJECTION",
       "void bad(void) { char cmd[128] = \"ls \"; char *d = getenv(\"DIR\"); if (!d) return; "
       "strcat(cmd, d); system(cmd); }\n"
       "void good(void) { char cmd[128]; char *d = getenv(\"DIR\"); if (!d) return; "
       "strcpy(cmd, d); strcpy(cmd, \"ls\"); system(cmd); }\n");
  both("COMMAND_INJECTION",
       "void bad(void) { char cmd[128]; char *d = getenv(\"DIR\"); if (!d) return; "
       "snprintf(cmd, sizeof cmd, \"ls %s\", d); system(cmd); }\n"
       "void good(void) { char cmd[128]; char *d = getenv(\"DIR\"); if (!d) return; "
       "snprintf(cmd, sizeof cmd, \"ls %zu\", strlen(d)); system(cmd); }\n");
}

TEST(T91Propagation, DuplicatesTokensAndFields) {
  both("COMMAND_INJECTION",
       "void bad(void) { char *e = getenv(\"X\"); if (!e) return; char *d = strdup(e); if (!d) "
       "return; char *t = strtok(d, \",\"); if (t) system(t); free(d); }\n"
       "void good(void) { char *d = strdup(\"a,b\"); if (!d) return; char *t = strtok(d, \",\"); "
       "if (t) system(t); free(d); }\n");
  both("COMMAND_INJECTION",
       "struct job { char *command; int id; };\n"
       "void bad(void) { struct job j; j.command = getenv(\"X\"); j.id = 1; system(j.command); }\n"
       "void good(void) { struct job j; j.command = \"ls\"; j.id = atoi(getenv(\"X\")); "
       "system(j.command); }\n");
}

TEST(T91Propagation, ByHandAndThroughElements) {
  both("COMMAND_INJECTION",
       "void bad(void) { char in[32]; char cmd[32]; if (!fgets(in, 32, stdin)) return; int i = 0; "
       "for (; in[i] && i < 31; i++) cmd[i] = in[i]; cmd[i] = 0; system(cmd); }\n"
       "void good(void) { char cmd[32]; int i = 0; for (; \"ls\"[i]; i++) cmd[i] = \"ls\"[i]; "
       "cmd[i] = 0; system(cmd); }\n");
}

TEST(T91Propagation, UnknownCodeMayReplaceABuffer) {
  both("COMMAND_INJECTION",
       "void bad(void) { char b[64]; if (!fgets(b, 64, stdin)) return; log_line(b); system(b); }\n"
       "void good(void) { char b[64]; if (!fgets(b, 64, stdin)) return; change(b); system(b); }\n");
}

TEST(T91Propagation, CppStrings) {
  const char* const code = R"(
namespace std {
struct string {
  string(); string(const char *); string(const string &);
  string &operator=(const char *); string &operator+=(const char *);
  string &append(const char *); const char *c_str() const;
};
string operator+(const string &, const char *);
struct istream { istream &operator>>(string &); };
extern istream cin;
istream &getline(istream &, string &);
struct ifstream { ifstream(); ifstream(const char *); void open(const char *); };
}
extern "C" { char *getenv(const char *); int system(const char *); }
void bad() { std::string s; std::cin >> s; std::string c = std::string("ls ") + s.c_str();
  system(c.c_str()); }
void badAppend() { std::string c("ls "); c += getenv("X"); system(c.c_str()); }
void badLine() { std::string s; std::getline(std::cin, s); system(s.c_str()); }
void badStream() { const char *p = getenv("X"); std::ifstream f; f.open(p); }
void badCtor() { std::ifstream f(getenv("X")); }
void good() { std::string c("ls "); c += "-l"; system(c.c_str()); std::ifstream f("a.txt"); }
)";
  const auto ds = analyzeSource(code, "cpp");
  EXPECT_GE(count(ds, "COMMAND_INJECTION", "bad"), 1) << describe(ds);
  EXPECT_GE(count(ds, "COMMAND_INJECTION", "badAppend"), 1) << describe(ds);
  EXPECT_GE(count(ds, "COMMAND_INJECTION", "badLine"), 1) << describe(ds);
  EXPECT_GE(count(ds, "PATH_TRAVERSAL", "badStream"), 1) << describe(ds);
  EXPECT_GE(count(ds, "PATH_TRAVERSAL", "badCtor"), 1) << describe(ds);
  EXPECT_EQ(count(ds, "COMMAND_INJECTION", "good") + count(ds, "PATH_TRAVERSAL", "good"), 0)
      << describe(ds);
}

// --- Sinks and what removes the claim ----------------------------------------

TEST(T91Sink, FormatString) {
  both("FORMAT_STRING", "void bad(void) { char b[64]; if (fgets(b, 64, stdin)) printf(b); }\n"
                        "void good(void) { char b[64]; if (fgets(b, 64, stdin)) "
                        "printf(\"%s\", b); }\n");
  both("FORMAT_STRING", "void bad(const char *msg) { printf(msg); }\n"
                        "void good(int n) { const char *msg = n ? \"a\\n\" : \"b\\n\"; "
                        "printf(msg); }\n");
  const auto ds = analyzeC("void f(const char *msg) { printf(msg); }\n");
  ASSERT_EQ(count(ds, "FORMAT_STRING"), 1) << describe(ds);
  for (const auto& d : ds) {
    if (d.checker.name == "FORMAT_STRING")
      EXPECT_LE(d.integrity, 2);
  }
  // The callers of a static function are all in this file.
  const auto local = analyzeC("static void g(const char *msg) { printf(msg); }\n"
                              "void h(void) { g(\"x\"); }\n");
  EXPECT_EQ(count(local, "FORMAT_STRING"), 0) << describe(local);
}

TEST(T91Sink, CommandsAndAllowList) {
  both("COMMAND_INJECTION",
       "void bad(void) { char *c = getenv(\"X\"); if (c) popen(c, \"r\"); }\n"
       "void good(void) { char *c = getenv(\"X\"); if (c && strcmp(c, \"status\") == 0) "
       "popen(c, \"r\"); }\n");
  both("COMMAND_INJECTION",
       "void bad(void) { char *c = getenv(\"X\"); if (c && strcmp(c, \"-h\") != 0) "
       "execl(\"/bin/sh\", \"sh\", \"-c\", c, (char *)0); }\n"
       "void good(void) { char *c = getenv(\"X\"); if (!c || strcmp(c, \"ls\") != 0) return; "
       "execl(\"/bin/sh\", \"sh\", \"-c\", c, (char *)0); }\n");
}

TEST(T91Sink, CharacterFilterAndTrimming) {
  both("COMMAND_INJECTION",
       // Cutting the newline off is no check.
       "void bad(void) { char b[64]; if (!fgets(b, 64, stdin)) return; char *nl = strchr(b, "
       "'\\n'); if (nl) *nl = 0; system(b); }\n"
       "void good(void) { char b[64]; if (!fgets(b, 64, stdin)) return; for (int i = 0; b[i]; "
       "i++) if (!isalnum((unsigned char)b[i])) return; system(b); }\n");
}

TEST(T91Sink, CharacterClassMacro) {
  // How glibc spells isalnum(c) for C.
  both("COMMAND_INJECTION",
       "const unsigned short **__ctype_b_loc(void);\n"
       "#define IS_ALNUM(c) ((*__ctype_b_loc())[(int)(c)] & (unsigned short)8)\n"
       "void bad(void) { char b[64]; if (!fgets(b, 64, stdin)) return; "
       "for (int i = 0; b[i]; i++) if (b[i] == '\\n') b[i] = 0; system(b); }\n"
       "void good(void) { char b[64]; if (!fgets(b, 64, stdin)) return; "
       "for (int i = 0; b[i]; i++) if (!IS_ALNUM(b[i])) return; system(b); }\n");
}

TEST(T91Sink, PathTraversal) {
  both("PATH_TRAVERSAL",
       "void bad(void) { char n[64]; char p[128]; if (!fgets(n, 64, stdin)) return; "
       "strcpy(p, \"/srv/\"); strcat(p, n); FILE *f = fopen(p, \"r\"); if (f) fclose(f); }\n"
       "void good(void) { char n[64]; char p[128]; if (!fgets(n, 64, stdin)) return; "
       "if (strchr(n, '/')) return; strcpy(p, \"/srv/\"); strcat(p, n); FILE *f = fopen(p, "
       "\"r\"); if (f) fclose(f); }\n");
  both("PATH_TRAVERSAL",
       "void bad(void) { char *n = getenv(\"NAME\"); if (n) unlink(n); }\n"
       "void good(void) { char *n = getenv(\"NAME\"); if (!n || strstr(n, \"..\")) return; "
       "unlink(n); }\n");
  both("PATH_TRAVERSAL",
       "void bad(void) { char *n = getenv(\"NAME\"); char full[4096]; if (n && realpath(n, full)) "
       "unlink(full); }\n"
       "void good(void) { char *n = getenv(\"NAME\"); char full[4096]; if (n && realpath(n, full) "
       "&& strncmp(full, \"/srv/\", 5) == 0) unlink(full); }\n");
}

TEST(T91Sink, ProgramArgumentsNameFiles) {
  const auto ds = analyzeC("int main(int argc, char **argv) { if (argc > 1) { FILE *f = "
                           "fopen(argv[1], \"r\"); if (f) fclose(f); } return 0; }\n");
  EXPECT_EQ(count(ds, "PATH_TRAVERSAL"), 0) << describe(ds);
}

TEST(T91Sink, SqlAndLdap) {
  both("SQL_INJECTION",
       "void bad(sqlite3 *db) { char q[128]; char *n = getenv(\"N\"); if (!n) return; "
       "sprintf(q, \"select * from t where n='%.20s'\", n); sqlite3_exec(db, q, 0, 0, 0); }\n"
       "void good(sqlite3 *db) { char q[128]; char *n = getenv(\"N\"); if (!n) return; "
       "sprintf(q, \"select * from t where id=%d\", atoi(n)); sqlite3_exec(db, q, 0, 0, 0); }\n");
  both("LDAP_INJECTION",
       "void bad(LDAP *l) { char q[128]; char *n = getenv(\"N\"); void *r; if (!n) return; "
       "snprintf(q, 128, \"(cn=%s)\", n); ldap_search_s(l, \"dc=x\", 2, q, 0, 0, &r); }\n"
       "void good(LDAP *l) { void *r; ldap_search_s(l, \"dc=x\", 2, \"(cn=a)\", 0, 0, &r); }\n");
}

TEST(T91Sink, LibraryPathAndSettings) {
  both("UNTRUSTED_LIBRARY_PATH",
       "void bad(void) { char *p = getenv(\"PLUGIN\"); if (p) dlopen(p, 2); }\n"
       "void good(void) { dlopen(\"/usr/lib/plugin.so\", 2); }\n");
  both("UNTRUSTED_LIBRARY_PATH",
       "void bad(void) { char b[128] = \"PATH=\"; if (fgets(b + 5, 100, stdin)) putenv(b); }\n"
       "void good(void) { static char b[128] = \"PATH=/bin\"; putenv(b); }\n");
  both("EXTERNAL_CONFIG_CONTROL",
       "void bad(int s) { char h[64]; long n = read(s, h, 63); if (n > 0) { h[n] = 0; "
       "sethostname(h, strlen(h)); } }\n"
       "void good(void) { sethostname(\"host\", 4); }\n");
}

TEST(T91Sink, LengthsAndIndexes) {
  both("UNTRUSTED_COPY",
       "void bad(void) { char d[16], s[16] = {0}; int n = atoi(getenv(\"N\")); memcpy(d, s, n); }\n"
       "void good(void) { char d[16], s[16] = {0}; int n = atoi(getenv(\"N\")); "
       "if (n < 0 || n > 16) return; memcpy(d, s, n); }\n");
  both("UNTRUSTED_COPY",
       "int bad(void) { int t[8] = {0}; int i; if (scanf(\"%d\", &i) != 1) return 0; "
       "if (i < 0) return 0; return t[i]; }\n"
       "int good(void) { int t[8] = {0}; int i; if (scanf(\"%d\", &i) != 1) return 0; "
       "if (i < 0 || i >= 8) return 0; return t[i]; }\n");
  both("UNTRUSTED_COPY", "int bad(void) { int t[8] = {0}; int i = atoi(getenv(\"I\")); "
                         "if (i >= 8) return 0; return t[i]; }\n"
                         "int good(void) { int t[8] = {0}; unsigned i = atoi(getenv(\"I\")); "
                         "return t[i % 8]; }\n");
}

TEST(T91Sink, UnboundedCopies) {
  both("UNTRUSTED_COPY",
       "void bad(void) { char d[8]; char *s = getenv(\"S\"); if (s) strcpy(d, s); }\n"
       "void good(void) { char d[8]; char *s = getenv(\"S\"); if (s && strlen(s) < sizeof d) "
       "strcpy(d, s); }\n");
  both("UNTRUSTED_COPY",
       "void bad(void) { char in[64], d[8]; if (fgets(in, 64, stdin)) strcpy(d, in); }\n"
       "void good(void) { char in[8], d[64]; if (fgets(in, 8, stdin)) strcpy(d, in); }\n");
}

// One defect, one report: the buffer checkers see the same access (T-90).
TEST(T91Sink, OneReportPerDefect) {
  // A call that cannot be told the size: the misuse, once.
  auto ds = analyzeC("void bad(void) { char d[8]; if (scanf(\"%s\", d) != 1) return; }\n"
                     "void good(void) { char d[8]; if (scanf(\"%7s\", d) != 1) return; }\n");
  ASSERT_EQ(ds.size(), 1u) << describe(ds);
  EXPECT_EQ(ds[0].checker.name, "STR_FUNC_MISUSE");
  // A length from outside that certainly leaves the buffer: the input, once,
  // with the taxonomy of both.
  ds = analyzeC(
      "void bad(void) { char d[8], s[64] = {0}; int n; if (scanf(\"%d\", &n) != 1) return; "
      "if (n > 16) memcpy(d, s, n); }\n");
  ASSERT_EQ(ds.size(), 1u) << describe(ds);
  EXPECT_EQ(ds[0].checker.name, "UNTRUSTED_COPY");
  EXPECT_NE(std::find(ds[0].taxonomy.cwe.begin(), ds[0].taxonomy.cwe.end(), 121),
            ds[0].taxonomy.cwe.end())
      << describe(ds);
}

TEST(T91Sink, LibraryModelsOfTheBufferCheckers) {
  both("UNTRUSTED_COPY", "void bad(void) { char d[8]; char *s = getenv(\"S\"); "
                         "if (s) __builtin_strcpy(d, s); }\n"
                         "void good(void) { char d[8]; __builtin_strcpy(d, \"x\"); }\n");
  both("COMMAND_INJECTION", "void bad(void) { char in[64], c[64]; if (fgets(in, 64, stdin)) "
                            "{ __builtin_memcpy(c, in, 64); system(c); } }\n"
                            "void good(void) { char c[64]; __builtin_memcpy(c, \"ls\", 3); "
                            "system(c); }\n");
}

TEST(T91Sink, PositionsFromScansAreNotInput) {
  both("UNTRUSTED_COPY",
       "void bad(void) { char in[64], d[8] = {0}; int at = 0; if (fgets(in, 64, stdin) && "
       "sscanf(in, \"%d\", &at) == 1) d[at] = 0; }\n"
       "void good(void) { char in[64]; int a = 0, b = 0; if (fgets(in, 64, stdin)) "
       "{ sscanf(in, \" %n%*s%n\", &a, &b); in[b] = 0; in[a] = 0; } }\n");
}

TEST(T91Sink, BlocksSizedFromTheLength) {
  both("UNTRUSTED_COPY",
       "void *xmalloc(size_t);\n"
       "void bad(void) { int n; if (scanf(\"%d\", &n) != 1) return; char *p = xmalloc(16); "
       "memcpy(p, p + 16, n); }\n"
       "void good(void) { int n; if (scanf(\"%d\", &n) != 1) return; char *p = xmalloc(n * 12); "
       "memset(p, 0, n * 12); }\n");
}

// A member checked keeps its check when it has to be read again.
TEST(T91Sink, ChecksOnMembersOfARecordFromInput) {
  both("UNTRUSTED_LOOP_BOUND",
       "struct H { int depth, len; }; void swab(int *);\n"
       "void bad(char *out, int s) { struct H h; if (fread(&h, 1, sizeof h, stdin) != sizeof h) "
       "return; if (s) swab(&h.len); if (h.depth > 100) return; "
       "for (int i = 0; i < h.len; i++) { *out++ = 0; swab((int *)out); } }\n"
       "void good(char *out, int s) { struct H h; if (fread(&h, 1, sizeof h, stdin) != sizeof h) "
       "return; if (s) swab(&h.len); if (h.len <= 0 || h.len > 100) return; "
       "for (int i = 0; i < h.len; i++) { *out++ = 0; swab((int *)out); } }\n");
}

TEST(T91Sink, AllocationsLoopsAndWaits) {
  // A check stays when unknown code in the loop makes the variable be re-read.
  both("UNTRUSTED_LOOP_BOUND",
       "void bad(void) { int n; if (scanf(\"%d\", &n) != 1) return; "
       "for (int i = 0; i < n; i++) log_line(\"x\"); }\n"
       "void good(void) { int n; if (scanf(\"%d\", &n) != 1) return; if (n > 20) return; "
       "for (int i = 0; i < n; i++) log_line(\"x\"); }\n");
  both("DYNAMIC_ALLOCATION_UNBOUNDED",
       "void bad(void) { int n = atoi(getenv(\"N\")); free(malloc(n)); }\n"
       "void good(void) { int n = atoi(getenv(\"N\")); if (n <= 0 || n > 4096) return; "
       "free(malloc(n)); }\n");
  both("DYNAMIC_ALLOCATION_UNBOUNDED",
       "void bad(void) { size_t n; if (scanf(\"%zu\", &n) != 1) return; char v[n]; v[0] = 0; }\n"
       "void good(void) { unsigned char n = getchar(); char v[n + 1]; v[0] = 0; }\n");
  both("UNTRUSTED_LOOP_BOUND",
       "void bad(void) { int n = atoi(getenv(\"N\")); for (int i = 0; i < n; i++) log_line(\"x\"); "
       "}\n"
       "void good(void) { int n = atoi(getenv(\"N\")); if (n > 100) return; "
       "for (int i = 0; i < n; i++) log_line(\"x\"); }\n");
  both("UNTRUSTED_LOOP_BOUND",
       "void bad(void) { unsigned s = atoi(getenv(\"N\")); sleep(s); }\n"
       "void good(void) { unsigned s = atoi(getenv(\"N\")); if (s < 10) sleep(s); }\n");
}

// --- Integers ----------------------------------------------------------------

TEST(T91Integer, Overflow) {
  both("INTEGER_OVERFLOW",
       "int bad(void) { int n; if (scanf(\"%d\", &n) != 1) return 0; return n + 1; }\n"
       "int good(void) { int n; if (scanf(\"%d\", &n) != 1) return 0; "
       "if (n < 1000 && n > -1000) return n + 1; return 0; }\n");
  both("INTEGER_OVERFLOW", "int bad(void) { int n = rand(); return n * 2; }\n"
                           "int good(void) { int n = rand() % 100; return n * 2; }\n");
  both("INTEGER_OVERFLOW",
       "int bad(void) { int n = atoi(getenv(\"N\")); return n * n; }\n"
       "int good(void) { int n = atoi(getenv(\"N\")); if (abs(n) < 100) return n * n; "
       "return 0; }\n");
  both("INTEGER_OVERFLOW",
       "void bad(void) { char c; if (scanf(\"%c\", &c) != 1) return; char r = c + 1; "
       "printf(\"%c\", r); }\n"
       "void good(void) { char c; if (scanf(\"%c\", &c) != 1) return; if (c < 100) { char r = "
       "c + 1; printf(\"%c\", r); } }\n");
  both("INTEGER_OVERFLOW",
       "unsigned bad(void) { unsigned n; if (scanf(\"%u\", &n) != 1) return 0; return n - 1; }\n"
       "unsigned good(void) { unsigned n; if (scanf(\"%u\", &n) != 1) return 0; "
       "return n > 0 ? n - 1 : 0; }\n");
  // The overflow guard by division.
  both("INTEGER_OVERFLOW",
       "void bad(void) { size_t n, m; if (scanf(\"%zu %zu\", &n, &m) != 2) return; "
       "free(malloc(n * m)); }\n"
       "void good(void) { size_t n, m; if (scanf(\"%zu %zu\", &n, &m) != 2) return; "
       "if (m != 0 && n > (size_t)-1 / m) return; free(malloc(n * m)); }\n");
}

TEST(T91Integer, DeliberateWrapAndSign) {
  // Juliet's RAND32: a random magnitude with a random sign, then a checked use.
  const auto ds = analyzeC("#define URAND() (((unsigned)rand() << 30) ^ (unsigned)rand())\n"
                           "void good(void) { int n = (int)(rand() & 1 ? URAND() : -URAND() - 1); "
                           "if (n < 100 && n > -100) printf(\"%d\", n + 1); }\n");
  EXPECT_EQ(count(ds, "INTEGER_OVERFLOW"), 0) << describe(ds);
  // The same in 64 bits, where the unsigned parts go past long long.
  const auto wide =
      analyzeC("#define URAND() (((unsigned long long)rand() << 60) ^ (unsigned long long)rand())\n"
               "void good(void) { long long n = (long long)(rand() & 1 ? URAND() : -URAND() - 1); "
               "if (n > -9223372036854775807LL - 1) { n--; printf(\"%lld\", n); } }\n");
  EXPECT_EQ(count(wide, "INTEGER_OVERFLOW"), 0) << describe(wide);
}

TEST(T91Integer, FloatDivisionGuards) {
  both("DIV_BY_ZERO",
       "void bad(void) { char b[32]; float d = 0.0f; if (fgets(b, 32, stdin)) d = atof(b); "
       "printf(\"%f\", 1.0 / d); }\n"
       "void good(void) { char b[32]; float d = 0.0f; if (fgets(b, 32, stdin)) d = atof(b); "
       "if (fabs(d) > 0.000001) printf(\"%f\", 1.0 / d); }\n");
}

TEST(T91Integer, ProductStoredInCharacter) {
  both("INTEGER_OVERFLOW",
       "void bad(void) { char c; if (scanf(\"%c\", &c) != 1) return; if (c > 0) { char r = "
       "c * 2; printf(\"%c\", r); } }\n"
       "void good(void) { char c; if (scanf(\"%c\", &c) != 1) return; if (c > 0 && c < 60) { "
       "char r = c * 2; printf(\"%c\", r); } }\n");
  both("TRUNCATED_CONVERSION",
       "void bad(void) { int n = rand(); char c = (char)n; printf(\"%d\", c); }\n"
       "void good(void) { int n = rand() % 100; char c = (char)n; printf(\"%d\", c); }\n");
}

TEST(T91Integer, ConversionsAndDivision) {
  both("TRUNCATED_CONVERSION",
       "char bad(void) { int n = atoi(getenv(\"N\")); return (char)n; }\n"
       "char good(void) { int n = atoi(getenv(\"N\")); if (n < 0 || n > 100) return 0; "
       "return (char)n; }\n");
  both("SIGN_EXTENSION",
       "void bad(char *d, const char *s) { short n = atoi(getenv(\"N\")); if (n < 100) "
       "memcpy(d, s, n); }\n"
       "void good(char *d, const char *s) { short n = atoi(getenv(\"N\")); if (n > 0 && n < 100) "
       "memcpy(d, s, n); }\n");
  both("DIV_BY_ZERO",
       "int bad(void) { int n = atoi(getenv(\"N\")); return 100 / n; }\n"
       "int good(void) { int n = atoi(getenv(\"N\")); if (n == 0) return 0; return 100 / n; }\n");
  both("DIV_BY_ZERO",
       "int bad(void) { float f = (float)atof(getenv(\"F\")); return (int)(100.0 / f); }\n"
       "int good(void) { float f = (float)atof(getenv(\"F\")); if (fabs(f) > 0.000001) "
       "return (int)(100.0 / f); return 0; }\n");
}

TEST(T91, TraceShowsSourceAndSink) {
  const auto ds = analyzeC("void f(void) {\n  char in[64];\n  char cmd[96] = \"ls \";\n"
                           "  if (!fgets(in, 64, stdin))\n    return;\n  strcat(cmd, in);\n"
                           "  system(cmd);\n}\n");
  ASSERT_EQ(count(ds, "COMMAND_INJECTION"), 1) << describe(ds);
  for (const auto& d : ds) {
    if (d.checker.name != "COMMAND_INJECTION")
      continue;
    std::string kinds;
    for (const auto& e : d.events)
      kinds += e.kind + " ";
    EXPECT_NE(kinds.find("source"), std::string::npos) << kinds;
    EXPECT_NE(kinds.find("flow"), std::string::npos) << kinds;
    EXPECT_EQ(d.events.back().kind, "sink") << kinds;
  }
}

// --- Across functions (T-88) -------------------------------------------------

namespace {

/// The source, the sink or the check is in a function `code` defines; `bad` and
/// `good` name where the report belongs (or must not be).
void acrossCalls(const std::string& checker, const std::string& code,
                 const std::string& bad = "bad", const std::string& good = "good") {
  const auto ds = analyzeC("int puts(const char *); void exit(int);\n" + code);
  EXPECT_GE(count(ds, checker, bad), 1) << checker << "\n" << code << describe(ds);
  EXPECT_EQ(count(ds, checker, good), 0) << checker << "\n" << code << describe(ds);
}

} // namespace

TEST(T91Calls, InputReturned) {
  acrossCalls("COMMAND_INJECTION",
              "static char *ask(void) { static char b[64]; if (!fgets(b, 64, stdin)) b[0] = 0; "
              "return b; }\n"
              "static char *fixed(void) { static char b[8] = \"ls\"; return b; }\n"
              "void bad(void) { system(ask()); }\n"
              "void good(void) { system(fixed()); }\n");
  acrossCalls("COMMAND_INJECTION",
              "static char *ask(void) { char *p = malloc(64); if (!p) exit(1); "
              "if (!fgets(p, 64, stdin)) p[0] = 0; return p; }\n"
              "static char *fixed(void) { return strdup(\"ls\"); }\n"
              "void bad(void) { char *c = ask(); system(c); free(c); }\n"
              "void good(void) { char *c = fixed(); if (c) system(c); free(c); }\n");
  acrossCalls("INTEGER_OVERFLOW", "static int ask(void) { return atoi(getenv(\"N\")); }\n"
                                  "static int fixed(void) { return 7; }\n"
                                  "int bad(void) { return ask() * 1000; }\n"
                                  "int good(void) { return fixed() * 1000; }\n");
}

TEST(T91Calls, InputThroughAPointerArgument) {
  acrossCalls("COMMAND_INJECTION",
              "static void fill(char *p) { if (!fgets(p, 64, stdin)) p[0] = 0; }\n"
              "static void reset(char *p) { strcpy(p, \"ls\"); }\n"
              "void bad(void) { char b[64] = \"\"; fill(b); system(b); }\n"
              "void good(void) { char b[64] = \"\"; fill(b); reset(b); system(b); }\n");
  // A callee that was followed did what its body says and no more.
  acrossCalls("COMMAND_INJECTION",
              "static void nothing(char *p) { (void)p; }\n"
              "void bad(void) { char b[64] = \"\"; if (fgets(b, 64, stdin)) { nothing(b); "
              "system(b); } }\n"
              "void good(void) { char b[64] = \"ls\"; nothing(b); system(b); }\n");
  acrossCalls("DYNAMIC_ALLOCATION_UNBOUNDED",
              "struct request { int count; };\n"
              "static void load(struct request *r) { r->count = atoi(getenv(\"N\")); }\n"
              "static void preset(struct request *r) { r->count = 4; }\n"
              "void bad(void) { struct request r; load(&r); free(malloc(r.count)); }\n"
              "void good(void) { struct request r; preset(&r); free(malloc(r.count)); }\n");
}

TEST(T91Calls, InputInARecordPassedByValue) {
  acrossCalls("COMMAND_INJECTION",
              "struct job { int id; char name[32]; };\n"
              "static struct job ask(void) { struct job j; j.id = 1; "
              "if (!fgets(j.name, 32, stdin)) j.name[0] = 0; return j; }\n"
              "static struct job fixed(void) { struct job j; j.id = 1; strcpy(j.name, \"ls\"); "
              "return j; }\n"
              "static void runBad(struct job j) { system(j.name); }\n"
              "static void runGood(struct job j) { system(j.name); }\n"
              "void a(void) { struct job j = ask(); runBad(j); }\n"
              "void b(void) { struct job j = fixed(); runGood(j); }\n",
              "runBad", "runGood");
}

TEST(T91Calls, SinkInTheCallee) {
  acrossCalls("COMMAND_INJECTION",
              "static void runBad(const char *c) { system(c); }\n"
              "static void runGood(const char *c) { system(c); }\n"
              "void a(void) { char b[64]; if (fgets(b, 64, stdin)) runBad(b); }\n"
              "void b(void) { runGood(\"ls\"); }\n",
              "runBad", "runGood");
  acrossCalls(
      "UNTRUSTED_COPY",
      "static void putBad(char *d, int i) { d[i] = 1; }\n"
      "static void putGood(char *d, int i) { d[i] = 1; }\n"
      "void a(void) { char d[16]; int i = atoi(getenv(\"I\")); if (i >= 0) putBad(d, i); }\n"
      "void b(void) { char d[16]; int i = atoi(getenv(\"I\")); if (i >= 0 && i < 16) "
      "putGood(d, i); }\n",
      "putBad", "putGood");
}

TEST(T91Calls, InputKeptInAPrivateGlobal) {
  acrossCalls("COMMAND_INJECTION",
              "static const char *badData, *goodData;\n"
              "static void runBad(void) { system(badData); }\n"
              "static void runGood(void) { system(goodData); }\n"
              "void a(void) { char b[64]; if (fgets(b, 64, stdin)) { badData = b; log_line(b); "
              "runBad(); } }\n"
              "void b(void) { goodData = \"ls\"; log_line(\"go\"); runGood(); }\n",
              "runBad", "runGood");
}

TEST(T91Calls, CheckInTheCallee) {
  // A predicate the caller acts on.
  acrossCalls(
      "UNTRUSTED_COPY",
      "static int inRange(int i) { return i >= 0 && i < 16; }\n"
      "static int notFive(int i) { return i != 5; }\n"
      "void bad(void) { char d[16]; int i = atoi(getenv(\"I\")); if (notFive(i)) d[i] = 1; }\n"
      "void good(void) { char d[16]; int i = atoi(getenv(\"I\")); if (inRange(i)) d[i] = 1; "
      "}\n");
  // One that does not return for bad values, against one that only remarks.
  acrossCalls(
      "UNTRUSTED_COPY",
      "static void require(int i) { if (i < 0 || i >= 16) exit(1); }\n"
      "static void remark(int i) { if (i < 0 || i >= 16) puts(\"odd\"); }\n"
      "void bad(void) { char d[16]; int i = atoi(getenv(\"I\")); remark(i); d[i] = 1; }\n"
      "void good(void) { char d[16]; int i = atoi(getenv(\"I\")); require(i); d[i] = 1; }\n");
  acrossCalls("COMMAND_INJECTION",
              "static int known(const char *c) { return strcmp(c, \"ls\") == 0; }\n"
              "static int empty(const char *c) { return c[0] == 0; }\n"
              "void bad(void) { char b[64]; if (fgets(b, 64, stdin) && !empty(b)) system(b); }\n"
              "void good(void) { char b[64]; if (fgets(b, 64, stdin) && known(b)) system(b); }\n");
  acrossCalls("COMMAND_INJECTION",
              "static int plain(const char *s) { for (; *s; s++) if (!isalnum(*s)) return 0; "
              "return 1; }\n"
              "static int count(const char *s) { int n = 0; for (; *s; s++) n++; return n; }\n"
              "void bad(void) { char b[64]; if (fgets(b, 64, stdin) && count(b)) system(b); }\n"
              "void good(void) { char b[64]; if (fgets(b, 64, stdin) && plain(b)) system(b); }\n");
}

TEST(T91Calls, TheCertainReportOfASinkStays) {
  // On its own the callee only sees a format of unknown origin.
  const auto ds = analyzeC("void show(const char *m) { printf(m); }\n"
                           "void a(void) { char b[64]; if (fgets(b, 64, stdin)) show(b); }\n");
  ASSERT_EQ(count(ds, "FORMAT_STRING", "show"), 1) << describe(ds);
  for (const auto& d : ds) {
    if (d.checker.name == "FORMAT_STRING") {
      EXPECT_EQ(d.integrity, 3) << describe(ds);
    }
  }
}

TEST(T91Calls, InputKeptInAMember) {
  // C++: without the prelude, whose C declarations are not all C++.
  const auto ds = analyzeSource(R"(
extern "C" { char *getenv(const char *); int system(const char *); char *strncpy(char *, const char *, unsigned long); }
struct Bad { char cmd[64]; void set(const char *c) { strncpy(cmd, c, 63); } void runBad() { system(cmd); } };
struct Good { char cmd[64]; void set(const char *c) { strncpy(cmd, c, 63); } void runGood() { system(cmd); } };
void a() { Bad r{}; const char *c = getenv("X"); if (c) { r.set(c); r.runBad(); } }
void b() { Good r{}; r.set("ls"); r.runGood(); }
)",
                                "cpp");
  EXPECT_GE(count(ds, "COMMAND_INJECTION", "runBad"), 1) << describe(ds);
  EXPECT_EQ(count(ds, "COMMAND_INJECTION", "runGood"), 0) << describe(ds);
}

TEST(T91Calls, ACalleeGuardsItsOwnArithmetic) {
  acrossCalls("INTEGER_OVERFLOW",
              "static void downBad(unsigned n) { printf(\"%u\", n - 1); }\n"
              "static void downGood(unsigned n) { if (n > 0) { n--; printf(\"%u\", n); } }\n"
              "void a(void) { downBad((unsigned)rand()); }\n"
              "void b(void) { downGood((unsigned)(rand() & 1 ? rand() : -rand() - 1)); }\n",
              "downBad", "downGood");
}

TEST(T91Propagation, ThroughAUnion) {
  both("INTEGER_OVERFLOW",
       "union two { int first; int second; };\n"
       "void bad(void) { union two u; u.first = atoi(getenv(\"N\")); printf(\"%d\", u.second + 1); "
       "}\n"
       "void good(void) { union two u; u.first = atoi(getenv(\"N\")); u.first = 4; "
       "printf(\"%d\", u.second + 1); }\n");
}
