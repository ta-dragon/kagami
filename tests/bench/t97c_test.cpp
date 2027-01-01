// T-97c — wrong taint and integer reports. Correct programs, written the ways
// different people check input, stay quiet (tests/fixtures/t97c); the same
// checks done wrong or not at all are still reported.
#include "review/support.h"

namespace {

std::string fixture(const std::string& name) {
  return slurp(std::string(KAGAMI_P1_FIXTURES_DIR) + "/../t97c/" + name);
}

/// The program behind the declarations standing in for its system headers.
std::string withDeclarations(const std::string& body, const std::string& ext) {
  std::istringstream in(body);
  std::string out = fixture(ext == "c" ? "prelude.h" : "prelude.hpp");
  for (std::string line; std::getline(in, line);) {
    if (line.rfind("#include", 0) != 0)
      out += line + "\n";
  }
  return out;
}

/// The programs are POSIX ones: `long` holds more than `int` on every host.
const char* const kTarget = "--target=x86_64-linux-gnu";

bool isStyle(const analysis::Defect& d) { return d.checker.id.rfind("KGM-STY-", 0) == 0; }

class Correct : public ::testing::TestWithParam<const char*> {};

TEST_P(Correct, NothingIsReported) {
  const std::string name = GetParam();
  const std::string ext = name.substr(name.find('.') + 1);
  const std::string body = fixture(name);
  ASSERT_FALSE(body.empty());
  std::vector<analysis::Defect> wrong;
  for (const auto& d : analyzeSource(withDeclarations(body, ext), ext, kTarget)) {
    // A buffer report of safe07.c's writer loop belongs to the buffer checkers.
    if (isStyle(d) || d.checker.name == "FORWARD_BUFFER_OVERFLOW")
      continue;
    wrong.push_back(d);
  }
  EXPECT_TRUE(wrong.empty()) << describe(wrong);
}

INSTANTIATE_TEST_SUITE_P(T97c, Correct,
                         ::testing::Values("safe01.c", "safe02.c", "safe03.c", "safe04.c",
                                           "safe05.c", "safe06.c", "safe07.c", "safe08.cpp",
                                           "safe09.cpp", "safe10.c"),
                         [](const auto& info) { return std::string(info.param).substr(0, 6); });

struct Twin {
  const char* name;
  const char* ext;
  const char* checker;
  const char* src;
};
void PrintTo(const Twin& t, std::ostream* os) { *os << t.name; }

class Defective : public ::testing::TestWithParam<Twin> {};

TEST_P(Defective, IsStillReported) {
  const Twin& t = GetParam();
  const auto defects = analyzeSource(withDeclarations(t.src, t.ext), t.ext, kTarget);
  EXPECT_TRUE(std::any_of(defects.begin(), defects.end(),
                          [&](const auto& d) { return d.checker.name == t.checker; }))
      << t.src << "\nreported:\n"
      << describe(defects);
}

const Twin kTwins[] = {
    // Range checks: one side only, the wrong variable, too late.
    {"UpperBoundOnly", "c", "UNTRUSTED_COPY", R"(
static int table[16];
void f(void) {
  int i;
  if (scanf("%d", &i) == 1 && i < 16)
    table[i] = 1;
})"},
    {"OtherVariableChecked", "c", "UNTRUSTED_COPY", R"(
static int table[16];
void f(void) {
  int i, j;
  if (scanf("%d %d", &i, &j) == 2 && j >= 0 && j < 16)
    table[i] = 1;
})"},
    {"ModuloOfSigned", "c", "UNTRUSTED_COPY", R"(
static int table[16];
void f(const char *s) {
  table[atoi(s) % 16] = 1;
}
int main(int argc, char **argv) {
  f(argv[1]);
  return 0;
})"},
    {"AbsoluteWithoutModulo", "c", "UNTRUSTED_COPY", R"(
static int table[64];
int main(int argc, char **argv) {
  long n = labs(atol(argv[1]));
  table[n] = 1;
  return 0;
})"},
    // Allocation sizes and arithmetic.
    {"UncheckedProduct", "c", "INTEGER_OVERFLOW", R"(
void f(void) {
  size_t n;
  if (scanf("%zu", &n) == 1)
    free(malloc(n * 16));
})"},
    {"QuotientOfAnotherNumber", "c", "INTEGER_OVERFLOW", R"(
void f(int x, int y, int z) {
  if (x >= 1000000 && y >= 10000 && x < INT_MAX / z)
    printf("%d\n", x * y);
})"},
    {"LastDigitNotChecked", "c", "INTEGER_OVERFLOW", R"(
int f(const char *s) {
  int n = 0;
  for (; *s >= '0' && *s <= '9'; s++) {
    if (n > INT_MAX / 10)
      return -1;
    n = n * 10 + (*s - '0');
  }
  return n;
})"},
    {"RoomForAnotherDivisor", "c", "INTEGER_OVERFLOW", R"(
int f(const char *s) {
  int n = 0;
  for (; *s >= '0' && *s <= '9'; s++) {
    int d = *s - '0';
    if (n > (INT_MAX - d) / 8)
      return -1;
    n = n * 10 + d;
  }
  return n;
})"},
    // Loops: only a halving or an end of input ends one by itself.
    {"CountedLoop", "c", "UNTRUSTED_LOOP_BOUND", R"(
void f(void) {
  unsigned n, i, sum = 0;
  if (scanf("%u", &n) != 1)
    return;
  for (i = 0; i < n; i++)
    sum ^= i;
  printf("%u\n", sum);
})"},
    {"AnotherNumberHalves", "c", "UNTRUSTED_LOOP_BOUND", R"(
void f(void) {
  unsigned n, i, step = 1024;
  if (scanf("%u", &n) != 1)
    return;
  for (i = 0; i < n; i++)
    step >>= 1;
  printf("%u\n", step);
})"},
    {"ReadsButNeverLeaves", "c", "UNTRUSTED_LOOP_BOUND", R"(
void f(void) {
  unsigned n, i;
  int c = 0;
  if (scanf("%u", &n) != 1)
    return;
  for (i = 0; i < n; i++)
    c ^= getchar();
  printf("%d\n", c);
})"},
    // Conversions: a constant which does not fit, a number from input.
    {"ConstantCastLosesBits", "c", "TRUNCATED_CONVERSION", R"(
void f(void) {
  char c = (char)0x1234;
  printf("%d\n", c);
})"},
    {"WideInputStoredNarrow", "c", "TRUNCATED_CONVERSION", R"(
void f(void) {
  int v;
  unsigned char b;
  if (scanf("%d", &v) != 1)
    return;
  b = v;
  printf("%d\n", b);
})"},
    {"ImplicitSameWidthLosesTheSign", "c", "TRUNCATED_CONVERSION", R"(
void f(void) {
  long long wide = 0x123456789LL;
  int narrow = (int)wide;
  printf("%d\n", narrow);
})"},
    // Programs: a shell reads its argument as commands.
    {"ShellGetsInput", "c", "COMMAND_INJECTION", R"(
void f(void) {
  char cmd[64];
  if (fgets(cmd, sizeof cmd, stdin))
    execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
})"},
    {"ProgramNamedByInput", "c", "COMMAND_INJECTION", R"(
void f(char *const argv[]) {
  char path[64];
  if (fgets(path, sizeof path, stdin))
    execv(path, argv);
})"},
    // Text checks.
    {"StringLengthOnly", "c", "COMMAND_INJECTION", R"(
void f(void) {
  const char *s = getenv("X");
  if (!s || strlen(s) > 100 || strlen(s) == 0)
    return;
  system(s);
})"},
    {"CalleeChecksNothing", "c", "PATH_TRAVERSAL", R"(
static int named(const char *s) {
  return s[0] != '\0';
}
void f(void) {
  char name[64];
  if (fgets(name, sizeof name, stdin) && named(name))
    fopen(name, "r");
})"},
    {"SlashFoundIsUsed", "cpp", "PATH_TRAVERSAL", R"(
void f() {
  std::string name;
  std::cin >> name;
  if (name.find('/') == std::string::npos)
    return;
  std::ifstream in(name);
  std::cout << in.good();
})"},
    {"EmptyCheckOnly", "cpp", "COMMAND_INJECTION", R"(
void f() {
  std::string name;
  std::cin >> name;
  if (name.empty() || name.size() > 32)
    return;
  std::system(name.c_str());
})"},
    {"NotInTheListIsUsed", "cpp", "COMMAND_INJECTION", R"(
void f() {
  static const std::set<std::string> blocked = {"rm", "dd", "su"};
  std::string c;
  std::cin >> c;
  if (blocked.count(c) != 0)
    return;
  std::system(c.c_str());
}
void g() {
  std::string c;
  std::cin >> c;
  if (c == "rm")
    return;
  std::system(c.c_str());
})"},
    {"AnyCharacterAllowed", "cpp", "COMMAND_INJECTION", R"(
static bool word(const std::string &s) {
  return std::any_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
}
void f() {
  std::string db;
  std::cin >> db;
  if (!word(db))
    return;
  std::system(db.c_str());
})"},
    {"RangeForChecksNothing", "cpp", "COMMAND_INJECTION", R"(
void f() {
  std::string name;
  std::cin >> name;
  int length = 0;
  for (char c : name) {
    (void)c;
    ++length;
  }
  std::system(name.c_str());
})"},
};

TEST(T97cGets, IsReportedOnce) {
  const auto defects = analyzeSource("char *gets(char *);\nint puts(const char *);\n"
                                     "void f(void) {\n  char d[64];\n  gets(d);\n  puts(d);\n}\n");
  std::vector<analysis::Defect> found;
  for (const auto& d : defects) {
    if (!isStyle(d))
      found.push_back(d);
  }
  ASSERT_EQ(found.size(), 1u) << describe(found);
  EXPECT_EQ(found[0].checker.name, "STR_FUNC_MISUSE");
  const auto& cwe = found[0].taxonomy.cwe;
  EXPECT_NE(std::find(cwe.begin(), cwe.end(), 242), cwe.end());
}

// A followed call must not lose what is known of the caller's strings.
TEST(T97cFacts, CallersStringSurvivesACall) {
  const auto defects = analyzeSource(R"(
char *strcpy(char *, const char *);
int puts(const char *);
static int count;
static void note(int x) {
  if (x)
    count++;
}
void after_call(int x) {
  char s[32];
  strcpy(s, "0123456789abcdef");
  note(x);
  char d[8];
  strcpy(d, s);
  puts(d);
})");
  EXPECT_TRUE(std::any_of(defects.begin(), defects.end(), [](const auto& d) {
    return d.checker.name == "FORWARD_BUFFER_OVERFLOW" && d.function == "after_call";
  })) << describe(defects);
}

// `!= 0.0` keeps a floating divisor away from zero.
TEST(T97cFloat, ComparedWithZeroIsNotDividedByZero) {
  const auto defects = analyzeSource(R"(
double f(int rows) {
  double area = 0.0, sum = 0.0;
  for (int y = 0; y < rows; y++) {
    sum += y;
    area++;
  }
  if (area != 0.0)
    sum /= area;
  return sum;
})");
  EXPECT_TRUE(std::none_of(defects.begin(), defects.end(), [](const auto& d) {
    return d.checker.name == "DIV_BY_ZERO";
  })) << describe(defects);
}

INSTANTIATE_TEST_SUITE_P(T97c, Defective, ::testing::ValuesIn(kTwins),
                         [](const auto& info) { return std::string(info.param.name); });

} // namespace
