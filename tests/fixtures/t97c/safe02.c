
/* 17: strtol with end pointer, errno and range */
static bool parse_port(const char *text, unsigned short *out) {
  char *end = NULL;
  errno = 0;
  long v = strtol(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || v < 1 || v > 65535)
    return false;
  *out = (unsigned short)v;
  return true;
}

/* 18: strtoul with a limit */
static int parse_count(const char *text, size_t *out) {
  char *end;
  errno = 0;
  unsigned long v = strtoul(text, &end, 10);
  if (errno == ERANGE || end == text || v > 1000)
    return -1;
  *out = v;
  return 0;
}

/* 19: strtol to int with INT_MIN/INT_MAX */
static int to_int(const char *s, int *result) {
  char *rest;
  long value;
  errno = 0;
  value = strtol(s, &rest, 0);
  if (rest == s || *rest)
    return EINVAL;
  if (errno || value < INT_MIN || value > INT_MAX)
    return ERANGE;
  *result = (int)value;
  return 0;
}

/* 20: isdigit loop with a length cap */
static int digits_value(const char *s) {
  size_t len = strlen(s);
  if (len == 0 || len > 6)
    return -1;
  int v = 0;
  for (size_t i = 0; i < len; i++) {
    if (!isdigit((unsigned char)s[i]))
      return -1;
    v = v * 10 + (s[i] - '0');
  }
  return v;
}

/* 21: overflow-checked accumulation */
static int accumulate(const char *s, unsigned *out) {
  unsigned v = 0;
  for (; isdigit((unsigned char)*s); s++) {
    unsigned d = (unsigned)(*s - '0');
    if (v > (UINT_MAX - d) / 10)
      return -1;
    v = v * 10 + d;
  }
  *out = v;
  return *s ? -1 : 0;
}

/* 22: stops before it grows too large */
static long limited_atol(const char *p) {
  long n = 0;
  while (*p >= '0' && *p <= '9') {
    n = n * 10 + (*p++ - '0');
    if (n > 100000)
      return -1;
  }
  return n;
}

/* 23: sscanf with widths and checks */
static void parse_date(const char *s) {
  int y, m, d;
  static const char *months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  if (sscanf(s, "%4d-%2d-%2d", &y, &m, &d) != 3)
    return;
  if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1970)
    return;
  printf("%d %s %d\n", d, months[m - 1], y);
}

/* 24: environment number with a default */
static int thread_count(void) {
  const char *s = getenv("THREADS");
  if (s == NULL || *s == '\0')
    return 4;
  char *end;
  long n = strtol(s, &end, 10);
  if (*end != '\0' || n <= 0 || n > 64)
    return 4;
  return (int)n;
}

/* 25: a percentage */
static void progress(const char *arg) {
  char bar[101];
  int pct = atoi(arg);
  if (pct > 100)
    pct = 100;
  if (pct < 0)
    pct = 0;
  memset(bar, '=', (size_t)pct);
  bar[pct] = '\0';
  puts(bar);
}

/* 26: average, guarded divisor */
static void average(void) {
  long sum = 0;
  int count = 0;
  int x;
  while (count < 1000 && scanf("%d", &x) == 1) {
    if (x < -10000 || x > 10000)
      continue;
    sum += x;
    count++;
  }
  if (count > 0)
    printf("%ld\n", sum / count);
}

/* 27: divisor from the command line */
static void split(const char *total, const char *parts) {
  int t = atoi(total);
  int p = atoi(parts);
  if (p <= 0 || t < 0) {
    fputs("bad arguments\n", stderr);
    return;
  }
  printf("%d rest %d\n", t / p, t % p);
}

/* 28: allow list of one character options */
static void set_mode(const char *arg) {
  static int modes[3];
  int slot;
  if (strcmp(arg, "read") == 0)
    slot = 0;
  else if (strcmp(arg, "write") == 0)
    slot = 1;
  else if (strcmp(arg, "append") == 0)
    slot = 2;
  else
    return;
  modes[slot]++;
  printf("%d\n", modes[slot]);
}

int main(int argc, char **argv) {
  unsigned short port;
  size_t count;
  int value;
  unsigned u;
  if (argc < 4)
    return 1;
  if (parse_port(argv[1], &port))
    printf("%u\n", (unsigned)port);
  if (parse_count(argv[2], &count) == 0)
    printf("%zu\n", count);
  if (to_int(argv[3], &value) == 0)
    printf("%d\n", value);
  printf("%d\n", digits_value(argv[1]));
  if (accumulate(argv[2], &u) == 0)
    printf("%u\n", u);
  printf("%ld\n", limited_atol(argv[3]));
  parse_date(argv[1]);
  printf("%d\n", thread_count());
  progress(argv[2]);
  average();
  split(argv[1], argv[2]);
  set_mode(argv[3]);
  return 0;
}
