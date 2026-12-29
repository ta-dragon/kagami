// docs/impl/0003 T-93 — API misuse and insecure settings. Every kind with a
// defect that is reported and the corrected code that is not. The functions of
// other systems are declared here, so the cases need no system headers but the
// C library's.
#include "review/support.h"

namespace {

struct Pair {
  const char* name;
  const char* id;
  const char* bad;
  const char* good;
  const char* ext = "c";
};

void PrintTo(const Pair& p, std::ostream* os) { *os << p.name; }

const char* const kPrelude = R"(
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
void use(void *);
)";

int hits(const Pair& p, const char* body) {
  const std::string prelude = std::string(p.ext) == "c"
                                  ? std::string(kPrelude)
                                  : "extern \"C\" {\n" + std::string(kPrelude) + "}\n";
  int n = 0;
  for (const auto& d : analyzeSource(prelude + body, p.ext))
    n += d.checker.id == p.id;
  return n;
}

class T93 : public ::testing::TestWithParam<Pair> {};

TEST_P(T93, ReportsTheDefectAndNotTheCorrection) {
  const Pair& p = GetParam();
  EXPECT_GT(hits(p, p.bad), 0) << p.bad;
  EXPECT_EQ(hits(p, p.good), 0) << p.good;
}

const Pair kPairs[] = {
    // --- ignored results ---------------------------------------------------
    {"IgnoredSetuid", "KGM-API-008", "int setuid(int);\nvoid f(void) { setuid(100); }\n",
     "int setuid(int);\nvoid f(void) { if (setuid(100) != 0) abort(); }\n"},
    {"IgnoredFgets", "KGM-API-008", "void f(void) { char b[8]; fgets(b, 8, stdin); puts(b); }\n",
     "void f(void) { char b[8]; if (fgets(b, 8, stdin)) puts(b); }\n"},
    {"ReadCheckedByStreamState", "KGM-API-008",
     "void f(FILE *s) { char b[8]; fread(b, 1, 8, s); use(b); }\n",
     "void f(FILE *s) { char b[8]; fread(b, 1, 8, s); if (ferror(s)) return; use(b); }\n"},
    {"CastToVoidSilences", "KGM-API-008",
     "int chdir(const char *);\nvoid f(void) { chdir(\"/\"); }\n",
     "int chdir(const char *);\nvoid f(void) { (void)chdir(\"/\"); }\n"},
    {"IgnoredScanf", "KGM-API-003", "void f(void) { int n = 0; scanf(\"%d\", &n); use(&n); }\n",
     "void f(void) { int n = 0; if (scanf(\"%d\", &n) == 1) use(&n); }\n"},
    // --- wrong checks ------------------------------------------------------
    {"FgetsAgainstEof", "KGM-API-009",
     "void f(void) { char b[8]; if (fgets(b, 8, stdin) == EOF) return; puts(b); }\n",
     "void f(void) { char b[8]; if (fgets(b, 8, stdin) == NULL) return; puts(b); }\n"},
    {"FputsAgainstZero", "KGM-API-009",
     "void f(void) { if (fputs(\"a\", stdout) == 0) abort(); }\n",
     "void f(void) { if (fputs(\"a\", stdout) == EOF) abort(); }\n"},
    {"CountThroughVariable", "KGM-API-009",
     "void f(FILE *s) { char b[8]; int n = fread(b, 1, 8, s); if (n < 0) return; use(b); }\n",
     "void f(FILE *s) { char b[8]; int n = fread(b, 1, 8, s); if (n < 8) return; use(b); }\n"},
    {"OpenAgainstZero", "KGM-API-009",
     "int open(const char *, int, ...);\nvoid f(void) { if (!open(\"a\", 0)) abort(); }\n",
     "int open(const char *, int, ...);\nvoid f(void) { if (open(\"a\", 0) == -1) abort(); }\n"},
    {"HandleAgainstWrongValue", "KGM-API-009",
     "void *CreateMutexA(void *, int, const char *);\n"
     "void f(void) { void *h = NULL; h = CreateMutexA(0, 0, 0); if (h == (void *)-1) abort(); }\n",
     "void *CreateMutexA(void *, int, const char *);\n"
     "void f(void) { void *h = NULL; h = CreateMutexA(0, 0, 0); if (h == NULL) abort(); }\n"},
    {"ExclusiveOpenAfterName", "KGM-SEC-001",
     "char *mktemp(char *);\nint open(const char *, int, ...);\n"
     "void f(char *t) { int d = open(mktemp(t), 0100, 0600); use(&d); }\n",
     "char *mktemp(char *);\nint open(const char *, int, ...);\n"
     "void f(char *t) { int d = open(mktemp(t), 0100 | 0200, 0600); use(&d); }\n"},
    {"StrcmpMagnitude", "KGM-API-002", "int f(const char *a) { return strcmp(a, \"x\") == 1; }\n",
     "int f(const char *a) { return strcmp(a, \"x\") > 0; }\n"},
    {"UnsignedBelowZero", "KGM-LOG-004", "int f(size_t n) { if (n < 0) return 1; return 0; }\n",
     "int f(size_t n) { if (n == 0) return 1; return 0; }\n"},
    // --- dangerous functions -----------------------------------------------
    {"Gets", "KGM-SEC-001", "char *gets(char *);\nvoid f(char *b) { gets(b); }\n",
     "void f(char *b) { if (!fgets(b, 8, stdin)) b[0] = 0; }\n"},
    {"TemporaryName", "KGM-SEC-001", "char *mktemp(char *);\nvoid f(char *t) { use(mktemp(t)); }\n",
     "int mkstemp(char *);\nvoid f(char *t) { int d = mkstemp(t); use(&d); }\n"},
    {"HostNameDecides", "KGM-SEC-001",
     "struct hostent { char *h_name; };\n"
     "int f(struct hostent *h) { return strcmp(h->h_name, \"a.example\") == 0; }\n",
     "struct hostent { char *h_name; };\nvoid f(struct hostent *h) { puts(h->h_name); }\n"},
    {"OpenCreateWithoutMode", "KGM-SEC-002",
     "#define O_CREAT 0100\nint open(const char *, int, ...);\n"
     "void f(void) { int d = open(\"a\", O_CREAT | 1); use(&d); }\n",
     "#define O_CREAT 0100\nint open(const char *, int, ...);\n"
     "void f(void) { int d = open(\"a\", O_CREAT | 1, 0600); use(&d); }\n"},
    {"WorldWritableChmod", "KGM-SEC-002",
     "int chmod(const char *, int);\nvoid f(void) { if (chmod(\"a\", 0666)) abort(); }\n",
     "int chmod(const char *, int);\nvoid f(void) { if (chmod(\"a\", 0644)) abort(); }\n"},
    {"UmaskZero", "KGM-SEC-002", "int umask(int);\nvoid f(void) { umask(0); }\n",
     "int umask(int);\nvoid f(void) { umask(077); }\n"},
    {"EveryRight", "KGM-SEC-002",
     "void *CreateDesktopA(const char *, const char *, void *, int, unsigned, void *);\n"
     "void f(void) { use(CreateDesktopA(\"d\", 0, 0, 0, 0x10000000, 0)); }\n",
     "void *CreateDesktopA(const char *, const char *, void *, int, unsigned, void *);\n"
     "void f(void) { use(CreateDesktopA(\"d\", 0, 0, 0, 1, 0)); }\n"},
    {"UnsafeInHandler", "KGM-SEC-003",
     "void (*signal(int, void (*)(int)))(int);\n"
     "static void on(int s) { printf(\"%d\", s); }\nvoid f(void) { signal(2, on); }\n",
     "void (*signal(int, void (*)(int)))(int);\nstatic volatile int seen;\n"
     "static void on(int s) { seen = s; }\nvoid f(void) { signal(2, on); }\n"},
    // --- cryptography ------------------------------------------------------
    {"BrokenCipher", "KGM-SEC-004",
     "const void *EVP_des_cbc(void);\nvoid f(void) { use((void *)EVP_des_cbc()); }\n",
     "const void *EVP_aes_256_gcm(void);\nvoid f(void) { use((void *)EVP_aes_256_gcm()); }\n"},
    {"CryptoApiDes", "KGM-SEC-004",
     "int CryptDeriveKey(long, unsigned, long, int, long *);\n"
     "void f(long p, long h, long *k) { if (!CryptDeriveKey(p, 0x6601, h, 0, k)) abort(); }\n",
     "int CryptDeriveKey(long, unsigned, long, int, long *);\n"
     "void f(long p, long h, long *k) { if (!CryptDeriveKey(p, 0x6610, h, 0, k)) abort(); }\n"},
    {"ShortRsaKey", "KGM-SEC-004",
     "int RSA_generate_key_ex(void *, int, void *, void *);\n"
     "void f(void *r, void *e) { if (!RSA_generate_key_ex(r, 1024, e, 0)) abort(); }\n",
     "int RSA_generate_key_ex(void *, int, void *, void *);\n"
     "void f(void *r, void *e) { if (!RSA_generate_key_ex(r, 3072, e, 0)) abort(); }\n"},
    {"DeriveWithoutData", "KGM-SEC-008",
     "int CryptCreateHash(long, unsigned, long, int, long *);\n"
     "int CryptHashData(long, const char *, int, int);\n"
     "int CryptDeriveKey(long, unsigned, long, int, long *);\n"
     "void f(long p, long *k) { long h = 0;\n"
     "  if (!CryptCreateHash(p, 0x800c, 0, 0, &h)) return;\n"
     "  if (!CryptDeriveKey(p, 0x6610, h, 0, k)) return; }\n",
     "int CryptCreateHash(long, unsigned, long, int, long *);\n"
     "int CryptHashData(long, const char *, int, int);\n"
     "int CryptDeriveKey(long, unsigned, long, int, long *);\n"
     "void f(long p, long *k, const char *s) { long h = 0;\n"
     "  if (!CryptCreateHash(p, 0x800c, 0, 0, &h)) return;\n"
     "  if (!CryptHashData(h, s, 3, 0)) return;\n"
     "  if (!CryptDeriveKey(p, 0x6610, h, 0, k)) return; }\n"},
    {"KeyFromRand", "KGM-SEC-005",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "void f(void *s) { unsigned char k[16]; for (int i = 0; i < 16; ++i) k[i] = rand();\n"
     "  if (AES_set_encrypt_key(k, 128, s)) abort(); }\n",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "int getentropy(void *, size_t);\n"
     "void f(void *s) { unsigned char k[16]; if (getentropy(k, 16)) abort();\n"
     "  if (AES_set_encrypt_key(k, 128, s)) abort(); }\n"},
    // --- secrets -----------------------------------------------------------
    {"WrittenPassword", "KGM-SEC-006",
     "int LogonUserA(const char *, const char *, const char *, int, int, void **);\n"
     "void f(void **h) { char b[32]; char *p = b; strcpy(p, \"Zq9-vault\");\n"
     "  if (!LogonUserA(\"u\", \"d\", p, 3, 0, h)) abort(); }\n",
     "int LogonUserA(const char *, const char *, const char *, int, int, void **);\n"
     "void f(void **h) { char b[32]; char *p = b; if (!fgets(p, 32, stdin)) return;\n"
     "  if (!LogonUserA(\"u\", \"d\", p, 3, 0, h)) abort(); }\n"},
    {"WrittenKey", "KGM-SEC-006",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "void f(void *s) { static const unsigned char k[4] = {1, 2, 3, 4};\n"
     "  if (AES_set_encrypt_key(k, 128, s)) abort(); }\n",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "void f(void *s, const unsigned char *k) { if (AES_set_encrypt_key(k, 128, s)) abort(); }\n"},
    {"PasswordVariable", "KGM-SEC-006", "const char *db_password = \"Zq9-vault\";\n",
     "const char *password_field = \"password\";\nconst char *db_password = \"\";\n"},
    {"ComparedPassword", "KGM-SEC-006",
     "int f(const char *password) { return strcmp(password, \"Zq9-vault\") == 0; }\n",
     "int f(const char *password, const char *stored) { return strcmp(password, stored) == 0; }\n"},
    {"PasswordFromSocket", "KGM-SEC-007",
     "int LogonUserA(const char *, const char *, const char *, int, int, void **);\n"
     "int recv(int, char *, int, int);\n"
     "void f(int s, void **h) { char p[32] = \"\"; if (recv(s, p, 31, 0) <= 0) return;\n"
     "  if (!LogonUserA(\"u\", \"d\", p, 3, 0, h)) abort(); }\n",
     "int LogonUserA(const char *, const char *, const char *, int, int, void **);\n"
     "int recv(int, char *, int, int);\nvoid decrypt(char *);\n"
     "void f(int s, void **h) { char p[32] = \"\"; if (recv(s, p, 31, 0) <= 0) return;\n"
     "  decrypt(p); if (!LogonUserA(\"u\", \"d\", p, 3, 0, h)) abort(); }\n"},
    {"KeyThroughWrapper", "KGM-SEC-006",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "static void seal(const unsigned char *k, void *s) { if (AES_set_encrypt_key(k, 128, s)) "
     "abort(); }\n"
     "void f(void *s) { unsigned char k[4] = {9, 8, 7, 6}; seal(k, s); }\n",
     "int AES_set_encrypt_key(const unsigned char *, int, void *);\n"
     "static void seal(const unsigned char *k, void *s) { if (AES_set_encrypt_key(k, 128, s)) "
     "abort(); }\n"
     "void f(void *s, const unsigned char *k) { seal(k, s); }\n"},
    {"TokenInHeader", "KGM-SEC-006",
     "void *curl_slist_append(void *, const char *);\n"
     "void f(void) { use(curl_slist_append(0, \"Authorization: Bearer q81Zk20dLs9\")); }\n",
     "void *curl_slist_append(void *, const char *);\n"
     "void f(void) { use(curl_slist_append(0, \"Authorization: Bearer %s\")); }\n"},
    {"OldRsaPadding", "KGM-SEC-004",
     "int EVP_PKEY_encrypt_init(void *);\nint EVP_PKEY_CTX_set_rsa_padding(void *, int);\n"
     "void f(void *c) { if (EVP_PKEY_encrypt_init(c) <= 0) return;\n"
     "  if (EVP_PKEY_CTX_set_rsa_padding(c, 1) <= 0) return; }\n",
     "int EVP_PKEY_encrypt_init(void *);\nint EVP_PKEY_CTX_set_rsa_padding(void *, int);\n"
     "void f(void *c) { if (EVP_PKEY_encrypt_init(c) <= 0) return;\n"
     "  if (EVP_PKEY_CTX_set_rsa_padding(c, 4) <= 0) return; }\n"},
    {"OtherNumberPointer", "KGM-API-013",
     "static void g(int *p) { use(p); }\nvoid f(void) { float x = 1; g(&x); }\n",
     "static void g(int *p) { use(p); }\nvoid f(void) { unsigned x = 1; g(&x); }\n"},
    {"ParsedPointer", "KGM-PTR-005",
     "int f(const char *s) { long v = strtol(s, 0, 10); return *(int *)v; }\n",
     "int f(const char *s) { long v = strtol(s, 0, 10); return (int)v; }\n"},
    // --- sizeof and pointers -------------------------------------------------
    {"SizeofPointer", "KGM-API-010", "void f(void) { int *p = malloc(sizeof(p)); use(p); }\n",
     "void f(void) { int *p = malloc(sizeof(*p)); use(p); }\n"},
    {"ArrayOfPointersIsRight", "KGM-API-010",
     "void f(char *d, const char *s) { memcpy(d, s, sizeof(s)); }\n",
     "void f(char **d, char **s) { memcpy(d, s, sizeof(*s)); memcpy(&d, &s, sizeof(s)); }\n"},
    {"ScaledTwice", "KGM-API-011", "int *f(int *p) { return p + sizeof(int); }\n",
     "int *f(int *p) { int a[4]; use(a); return p + sizeof(a) / sizeof(a[0]); }\n"},
    {"DifferentObjects", "KGM-PTR-001",
     "long f(void) { char a[8] = \"a\", b[8] = \"b\"; char *p = strchr(a, 'a'); return p - b; }\n",
     "long f(void) { char a[8] = \"a\"; char *p = strchr(a, 'a'); return p - a; }\n"},
    {"FixedAddress", "KGM-PTR-002", "void f(void) { char *p = (char *)0x400000; use(p); }\n",
     "void f(void) { volatile int *r = (volatile int *)0x400000; *r = 1; }\n"},
    {"LargerStructure", "KGM-PTR-003",
     "struct two { int a, b; };\nvoid f(void) { int x = 0; struct two *t = (struct two *)&x; "
     "use(t); }\n",
     "struct two { int a, b; };\nvoid f(void) { struct two x = {0, 0}; struct two *t = &x; use(t); "
     "}\n"},
    {"WiderThroughVoid", "KGM-PTR-003",
     "int f(void) { short s = 1; void *v = &s; return *(int *)v; }\n",
     "int f(void) { int s = 1; void *v = &s; return *(int *)v; }\n"},
    {"BeyondMember", "KGM-PTR-004",
     "void f(void) { struct { char c; int i; } s; char *p = &s.c; *(int *)(p + 4) = 5; use(&s); "
     "}\n",
     "void f(void) { struct { char c; int i; } s; int *p = &s.i; *p = 5; use(&s); }\n"},
    {"ReturnsLocal", "KGM-CXX-001",
     "char *f(void) { char b[8] = \"x\"; char *p = &b[1]; return p; }\n",
     "char *f(void) { static char b[8] = \"x\"; char *p = &b[1]; return p; }\n"},
    {"ReturnsLocalReference", "KGM-CXX-001", "int &f() { int x = 1; return x; }\n",
     "int &f(int &x) { int &y = x; return y; }\n", "cpp"},
    // --- arguments -----------------------------------------------------------
    {"TooFewArguments", "KGM-API-012", "void f(void) { printf(\"%d %d\\n\", 1); }\n",
     "void f(void) { printf(\"%d %d%%\\n\", 1, 2); }\n"},
    {"WrongArgumentType", "KGM-API-012", "void f(char *d) { sprintf(d, \"%s\", 5); }\n",
     "void f(char *d) { sprintf(d, \"%*d %.3s %zu %5.1f\", 3, 5, \"ab\", sizeof(d), 1.0f); }\n"},
    {"ScanWithoutAddress", "KGM-API-012", "int f(int n) { return scanf(\"%d\", n); }\n",
     "int f(int n, double d, char *s) { return scanf(\"%d %lf %9s %*d\", &n, &d, s); }\n"},
    {"OtherSignature", "KGM-API-013",
     "static void g(int a, int b) { use(&a); use(&b); }\n"
     "void f(void) { ((void (*)(int))g)(1); }\n",
     "static void g(int a, int b) { use(&a); use(&b); }\n"
     "void f(void) { ((void (*)(int, int))g)(1, 2); }\n"},
    {"SwappedMemset", "KGM-API-014", "void f(char *p) { memset(p, 100, 0); }\n",
     "void f(char *p) { memset(p, 0, 100); }\n"},
    {"OverlappingCopy", "KGM-API-005",
     "void f(void) { char b[16] = \"abc\"; memcpy(b + 1, b, 8); use(b); }\n",
     "void f(void) { char b[16] = \"abc\"; memmove(b + 1, b, 8); memcpy(b + 8, b, 8); use(b); }\n"},
    {"SmallPathBuffer", "KGM-API-015",
     "char *realpath(const char *, char *);\nvoid f(void) { char b[64]; use(realpath(\"a\", b)); "
     "}\n",
     "char *realpath(const char *, char *);\nvoid f(void) { char b[4096]; use(realpath(\"a\", b)); "
     "}\n"},
    // --- errors and exceptions ------------------------------------------------
    {"EmptyErrorBranch", "KGM-LOG-012",
     "void f(void) { FILE *s = fopen(\"a\", \"r\"); if (s == NULL) { } use(s); }\n",
     "void f(void) { FILE *s = fopen(\"a\", \"r\"); if (s == NULL) { return; } use(s); }\n"},
    {"BroadCatch", "KGM-CXX-009", "void g();\nvoid f() { try { g(); } catch (...) { use(0); } }\n",
     "void g();\nvoid f() { try { g(); } catch (...) { use(0); throw; } }\n", "cpp"},
    {"EmptyCatch", "KGM-CXX-010", "void g();\nvoid f() { try { g(); } catch (int) { } }\n",
     "void g();\nvoid f() { try { g(); } catch (int e) { use(&e); } }\n", "cpp"},
    {"GenericThrow", "KGM-CXX-011",
     "namespace std { struct exception {}; struct bad : exception {}; }\n"
     "void f() { throw std::exception(); }\n",
     "namespace std { struct exception {}; struct bad : exception {}; }\n"
     "void f() { throw std::bad(); }\n",
     "cpp"},
    {"CaughtByValue", "KGM-CG-007",
     "namespace std { struct exception {}; }\nvoid g();\n"
     "void f() { try { g(); } catch (std::exception e) { use(&e); } }\n",
     "namespace std { struct exception {}; }\nvoid g();\n"
     "void f() { try { g(); } catch (const std::exception &e) { use((void *)&e); } }\n",
     "cpp"},
};

INSTANTIATE_TEST_SUITE_P(Api, T93, ::testing::ValuesIn(kPairs),
                         [](const auto& info) { return std::string(info.param.name); });

} // namespace
