
static int table[64];

/* a flag variable holds the verdict */
static void flag_variable(void) {
  int n;
  if (scanf("%d", &n) != 1)
    return;
  bool valid = n >= 0 && n < 64;
  if (!valid) {
    puts("bad");
    return;
  }
  table[n] = 1;
}

static void flag_variable_int(const char *s) {
  int n = atoi(s);
  int ok = (n > 0) && (n <= 64);
  if (ok)
    table[n - 1] = 2;
}

/* ask again until it fits */
static void ask_again(void) {
  int n = -1;
  do {
    if (scanf("%d", &n) != 1)
      return;
  } while (n < 0 || n >= 64);
  table[n] = 3;
}

static void shrink_until(const char *s) {
  unsigned long n = strtoul(s, NULL, 10);
  while (n >= 64)
    n /= 2;
  table[n] = 4;
}

static void clear_high(const char *s) {
  unsigned n = (unsigned)atoi(s);
  n &= ~(~0u << 6);
  table[n] = 5;
}

static void by_sizeof(const char *s) {
  size_t n = (size_t)atoi(s);
  table[n % (sizeof table / sizeof *table)] = 6;
}

static void absolute(const char *s) {
  long n = atol(s);
  n = labs(n % 64);
  table[n] = 7;
}

/* unsigned difference after a comparison */
static void difference(const char *a, const char *b) {
  size_t x = strtoul(a, NULL, 10);
  size_t y = strtoul(b, NULL, 10);
  if (x >= y && x - y < 64)
    table[x - y] = 8;
}

/* last character of a non-empty line */
static void chomp(void) {
  char line[80];
  if (!fgets(line, sizeof line, stdin))
    return;
  size_t len = strlen(line);
  if (len > 0 && line[len - 1] == '\n')
    line[len - 1] = '\0';
  fputs(line, stdout);
}

static void chomp_getline(void) {
  char *line = NULL;
  size_t cap = 0;
  ssize_t len;
  while ((len = getline(&line, &cap, stdin)) != -1) {
    if (len > 0 && line[len - 1] == '\n')
      line[--len] = '\0';
    printf("%zd %s\n", len, line);
  }
  free(line);
}

static void terminate_read(void) {
  char buf[129];
  size_t n = fread(buf, 1, 128, stdin);
  buf[n] = '\0';
  puts(buf);
}

static void terminate_recv(int fd) {
  char buf[64];
  ssize_t r = recv(fd, buf, sizeof(buf) - 1, 0);
  if (r <= 0)
    return;
  buf[r] = 0;
  puts(buf);
}

enum color { RED, GREEN, BLUE, COLOR_COUNT };

static void to_enum(const char *s) {
  static const char *const names[COLOR_COUNT] = {"red", "green", "blue"};
  int v = atoi(s);
  enum color c;
  if (v < RED || v >= COLOR_COUNT)
    return;
  c = (enum color)v;
  puts(names[c]);
}

struct config {
  int workers;
  int queue;
  int buffer;
};

static int validate(const struct config *c) {
  if (c->workers < 1 || c->workers > 32)
    return -1;
  if (c->queue < 0 || c->queue > 1024)
    return -1;
  if (c->buffer < 64 || c->buffer > 65536)
    return -1;
  return 0;
}

static void configure(const char *a, const char *b, const char *d) {
  struct config c = {atoi(a), atoi(b), atoi(d)};
  if (validate(&c) != 0)
    return;
  int *jobs = calloc((size_t)c.workers * (size_t)c.queue + 1, sizeof *jobs);
  char *buf = malloc((size_t)c.buffer);
  if (jobs && buf) {
    jobs[c.workers - 1] = 1;
    buf[c.buffer - 1] = 0;
  }
  free(jobs);
  free(buf);
}

static bool checked_mul(size_t a, size_t b, size_t *out) {
  if (a != 0 && b > SIZE_MAX / a)
    return false;
  *out = a * b;
  return true;
}

static void image(const char *w, const char *h) {
  size_t width = strtoul(w, NULL, 10);
  size_t height = strtoul(h, NULL, 10);
  size_t pixels, bytes;
  if (!checked_mul(width, height, &pixels) || !checked_mul(pixels, 4, &bytes))
    return;
  unsigned char *p = malloc(bytes);
  if (p && bytes > 0)
    p[0] = 0;
  free(p);
}

static void capped_product(const char *a) {
  int x = atoi(a);
  if (x > 1000000)
    x = 1000000;
  if (x < -1000000)
    x = -1000000;
  printf("%d\n", x * 1000);
}

static void wide_product(const char *a, const char *b) {
  int x = atoi(a), y = atoi(b);
  long long total = (long long)x * y;
  printf("%lld\n", total);
}

static void guarded_divisions(const char *a, const char *b) {
  int num = atoi(a);
  int den = atoi(b);
  if (den == 0)
    den = 1;
  if (num == INT_MIN && den == -1)
    return;
  printf("%d\n", num / den);
  unsigned u = (unsigned)atoi(b);
  printf("%u\n", u ? 100u / u : 0u);
  unsigned v = (unsigned)atoi(a);
  if (v < 1000)
    printf("%u\n", 100u / (v + 1));
}

static void chosen_format(const char *mode, int value) {
  const char *fmt = strcmp(mode, "hex") == 0 ? "%x\n" : "%d\n";
  printf(fmt, value);
}

static void narrow_safely(const char *s) {
  unsigned v = (unsigned)strtoul(s, NULL, 10);
  unsigned char low = (unsigned char)(v % 256);
  char seven = (char)(v & 0x7f);
  uint16_t half = (uint16_t)(v & 0xffff);
  printf("%u %d %u\n", low, seven, half);
  size_t len = strlen(s);
  if (len > INT_MAX)
    return;
  int n = (int)len;
  printf("%.*s\n", n, s);
}

static void with_snprintf_result(const char *s) {
  char out[32];
  int n = snprintf(out, sizeof out, "[%s]", s);
  if (n < 0)
    return;
  if ((size_t)n >= sizeof out)
    n = sizeof out - 1;
  out[n] = '\0';
  puts(out);
}

/* characters checked with strspn */
static void spn_name(const char *s) {
  char path[128];
  if (strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789_") != strlen(s))
    return;
  snprintf(path, sizeof path, "data/%s.txt", s);
  FILE *f = fopen(path, "r");
  if (f)
    fclose(f);
}

static void cspn_name(const char *s) {
  char path[128];
  if (s[strcspn(s, "/\\.")] != '\0')
    return;
  snprintf(path, sizeof path, "data/%s", s);
  if (remove(path) != 0)
    puts("kept");
}

static void brk_command(const char *host) {
  char cmd[128];
  if (strpbrk(host, ";&|`$<>()\"' \n") != NULL || host[0] == '-')
    return;
  snprintf(cmd, sizeof cmd, "host %s", host);
  system(cmd);
}

static int safe_chars(const char *s) {
  for (size_t i = 0; s[i] != '\0'; i++) {
    unsigned char c = (unsigned char)s[i];
    if (!isalnum(c) && c != '-')
      return 0;
  }
  return 1;
}

static void helper_checked_command(const char *unit) {
  char cmd[128];
  if (!safe_chars(unit))
    return;
  snprintf(cmd, sizeof cmd, "systemctl status %s", unit);
  system(cmd);
}

static void matched(const char *version) {
  regex_t re;
  char cmd[64];
  if (regcomp(&re, "^[0-9]+\\.[0-9]+$", REG_EXTENDED) != 0)
    return;
  if (regexec(&re, version, 0, NULL, 0) == 0) {
    snprintf(cmd, sizeof cmd, "git checkout v%s", version);
    system(cmd);
  }
  regfree(&re);
}

static void index_checked_by_helper_result(const char *s) {
  char *end;
  long i = strtol(s, &end, 10);
  if (end == s || i < 0 || (size_t)i >= sizeof table / sizeof table[0])
    goto fail;
  table[i] = 9;
  return;
fail:
  fputs("bad index\n", stderr);
}

int main(int argc, char **argv) {
  if (argc < 4)
    return 1;
  flag_variable();
  flag_variable_int(argv[1]);
  ask_again();
  shrink_until(argv[1]);
  clear_high(argv[1]);
  by_sizeof(argv[2]);
  absolute(argv[3]);
  difference(argv[1], argv[2]);
  chomp();
  chomp_getline();
  terminate_read();
  terminate_recv(0);
  to_enum(argv[1]);
  configure(argv[1], argv[2], argv[3]);
  image(argv[1], argv[2]);
  capped_product(argv[1]);
  wide_product(argv[1], argv[2]);
  guarded_divisions(argv[1], argv[2]);
  chosen_format(argv[1], argc);
  narrow_safely(argv[1]);
  with_snprintf_result(argv[1]);
  spn_name(argv[2]);
  cspn_name(argv[3]);
  brk_command(argv[1]);
  helper_checked_command(argv[2]);
  matched(argv[3]);
  index_checked_by_helper_result(argv[1]);
  printf("%d\n", table[0]);
  return 0;
}
