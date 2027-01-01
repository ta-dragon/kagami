
/* 60: x < INT_MAX / y */
static int product(const char *a, const char *b) {
  int x = atoi(a);
  int y = atoi(b);
  if (x <= 0 || y <= 0)
    return 0;
  if (x > INT_MAX / y)
    return -1;
  return x * y;
}

static int product_below(const char *a, const char *b) {
  int x = atoi(a);
  int y = atoi(b);
  if (x >= 0 && y > 0) {
    if (x < INT_MAX / y)
      return x * y;
  }
  return 0;
}

/* 62: addition guarded */
static int add_checked(int a, int b, int *out) {
  if ((b > 0 && a > INT_MAX - b) || (b < 0 && a < INT_MIN - b))
    return 0;
  *out = a + b;
  return 1;
}

/* 63: builtins */
static size_t total_size(const char *a, const char *b) {
  size_t n = strtoul(a, NULL, 10);
  size_t s = strtoul(b, NULL, 10);
  size_t t;
  if (__builtin_mul_overflow(n, s, &t))
    return 0;
  if (__builtin_add_overflow(t, 16, &t))
    return 0;
  return t;
}

static int sum_builtin(const char *a, const char *b) {
  int r;
  if (__builtin_add_overflow(atoi(a), atoi(b), &r))
    return 0;
  return r;
}

/* 65: a wider type then a check */
static int scale(const char *a) {
  int v = atoi(a);
  long long wide = (long long)v * 1000;
  if (wide > INT_MAX || wide < INT_MIN)
    return 0;
  return (int)wide;
}

static unsigned area(uint16_t w, uint16_t h) {
  uint32_t a = (uint32_t)w * (uint32_t)h;
  return a;
}

/* 67: unsigned wraparound on purpose */
static uint32_t fnv1a(const char *s) {
  uint32_t h = 2166136261u;
  for (; *s; s++) {
    h ^= (unsigned char)*s;
    h *= 16777619u;
  }
  return h;
}

static unsigned long djb2(void) {
  unsigned long h = 5381;
  int c;
  while ((c = getchar()) != EOF)
    h = h * 33 + (unsigned long)c;
  return h;
}

static uint32_t xorshift(uint32_t x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x;
}

static uint32_t lcg(void) {
  static uint32_t state = 1;
  state = state * 1103515245u + 12345u;
  return state >> 16;
}

/* 71: checksum folded into a byte */
static uint8_t checksum(void) {
  unsigned char buf[128];
  size_t n = fread(buf, 1, sizeof buf, stdin);
  unsigned sum = 0;
  for (size_t i = 0; i < n; i++)
    sum += buf[i];
  return (uint8_t)(sum & 0xFF);
}

/* 72: bytes assembled into a word */
static uint32_t be32(void) {
  unsigned char b[4];
  if (fread(b, 1, 4, stdin) != 4)
    return 0;
  return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}

/* 73: a word split into bytes */
static void split_word(uint32_t v, unsigned char *out) {
  out[0] = (unsigned char)(v >> 24);
  out[1] = (unsigned char)(v >> 16);
  out[2] = (unsigned char)(v >> 8);
  out[3] = (unsigned char)v;
}

/* 74: narrowing after a range check */
static uint8_t level(const char *s) {
  long v = strtol(s, NULL, 10);
  if (v < 0 || v > UINT8_MAX)
    v = 0;
  return (uint8_t)v;
}

static short temperature(void) {
  int t;
  if (scanf("%d", &t) != 1 || t < -100 || t > 200)
    return 0;
  return (short)t;
}

/* 76: a difference of two bounded values */
static size_t remaining_room(const char *s) {
  char buf[64];
  size_t used = strlen(s);
  if (used >= sizeof buf)
    return 0;
  memcpy(buf, s, used + 1);
  return sizeof buf - used;
}

/* 77: elapsed seconds, bounded input */
static long seconds(const char *h, const char *m) {
  int hours = atoi(h);
  int minutes = atoi(m);
  if (hours < 0 || hours > 23 || minutes < 0 || minutes > 59)
    return -1;
  return hours * 3600 + minutes * 60;
}

/* 78: a counter of options that cannot run away */
static int verbosity(int argc, char **argv) {
  int v = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-v") == 0 && v < 3)
      v++;
  }
  return v;
}

/* 79: negation guarded */
static int magnitude(const char *s) {
  int v = atoi(s);
  if (v == INT_MIN)
    return INT_MAX;
  return v < 0 ? -v : v;
}

/* 80: percentages in floating point */
static double ratio(const char *a, const char *b) {
  double x = atof(a);
  double y = atof(b);
  if (y == 0.0)
    return 0.0;
  return x / y;
}

int main(int argc, char **argv) {
  int out;
  unsigned char bytes[4];
  if (argc < 3)
    return 1;
  printf("%d %d\n", product(argv[1], argv[2]), product_below(argv[1], argv[2]));
  if (add_checked(atoi(argv[1]), atoi(argv[2]), &out))
    printf("%d\n", out);
  printf("%zu %d\n", total_size(argv[1], argv[2]), sum_builtin(argv[1], argv[2]));
  printf("%d %u\n", scale(argv[1]), area(3, 4));
  printf("%u %lu %u %u\n", fnv1a(argv[1]), djb2(), xorshift((uint32_t)rand()), lcg());
  printf("%u %u\n", checksum(), be32());
  split_word(fnv1a(argv[2]), bytes);
  printf("%u %u %d\n", bytes[0], level(argv[1]), temperature());
  printf("%zu %ld\n", remaining_room(argv[1]), seconds(argv[1], argv[2]));
  printf("%d %d %f\n", verbosity(argc, argv), magnitude(argv[1]), ratio(argv[1], argv[2]));
  return 0;
}
