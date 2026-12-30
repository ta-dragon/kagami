
typedef long NTSTATUS;
typedef int status32;

/* constants whose bits fit the type */
static int all_ones(void) {
  int x = 0xffffffff;
  unsigned char mask = 0xff;
  signed char marker = (signed char)0xB0;
  char lead = (char)0xEF;
  status32 failed = 0xC0000001;
  short top = (short)0x8000;
  return x + mask + marker + lead + failed + top;
}

static status32 status_of(int ok) {
  if (ok)
    return 0;
  return 0xC000000D;
}

static void emit_bom(char *out) {
  out[0] = (char)0xEF;
  out[1] = (char)0xBB;
  out[2] = (char)0xBF;
}

/* bytes swapped through an unsigned char pointer */
static uint32_t swap4(uint32_t sv) {
  uint32_t rv;
  uint8_t *s = (uint8_t *)(void *)&sv;
  uint8_t *d = (uint8_t *)(void *)&rv;
  d[0] = s[3];
  d[1] = s[2];
  d[2] = s[1];
  d[3] = s[0];
  return rv;
}

static uint16_t swap2(uint16_t v) {
  unsigned char *p = (unsigned char *)&v;
  unsigned char t = p[0];
  p[0] = p[1];
  p[1] = t;
  return v;
}

static void convert_input(void) {
  uint32_t word;
  if (fread(&word, sizeof word, 1, stdin) != 1)
    return;
  printf("%u %u\n", swap4(word), swap2((uint16_t)(word & 0xffff)));
}

/* rounds are bounded by the width */
static unsigned log2_of(unsigned long a) {
  unsigned l;
  for (l = 0; a > 1; l++)
    a >>= 1;
  return l;
}

static unsigned decimal_width(unsigned long v) {
  unsigned w = 1;
  while (v >= 10) {
    v /= 10;
    w++;
  }
  return w;
}

static void widths(const char *s) {
  unsigned long n = strtoul(s, NULL, 10);
  printf("%u %u\n", log2_of(n), decimal_width(n));
}

/* a loop that ends with the input */
static void consume(int fd) {
  char chunk[512];
  unsigned long long total = 0;
  for (;;) {
    ssize_t n = read(fd, chunk, sizeof chunk);
    if (n <= 0)
      break;
    total += (unsigned long long)n;
  }
  printf("%llu\n", total);
}

static void count_words(void) {
  int c;
  long words = 0;
  int inside = 0;
  while ((c = getchar()) != EOF) {
    if (c == ' ' || c == '\n') {
      inside = 0;
    } else if (!inside) {
      inside = 1;
      words++;
    }
  }
  printf("%ld\n", words);
}

/* compare a product without forming it too early */
static int multiply_cmp(int x, int y, int v) {
  if (x == 0 || y == 0)
    return -1;
  if (x < INT_MAX / y) {
    int xy = x * y;
    if (xy > v)
      return 1;
    return xy == v ? 0 : -1;
  }
  return 1;
}

static void compare(const char *a, const char *b) {
  int x = atoi(a), y = atoi(b);
  if (x < 0 || y < 0)
    return;
  printf("%d\n", multiply_cmp(x, y, 100000));
  printf("%d\n", multiply_cmp(100000, 100000, x));
}

/* the number of bytes used so far */
struct writer {
  int fd;
  size_t remaining;
  char buffer[8192];
};

static char *buffer_position(struct writer *w) {
  return w->buffer + (sizeof w->buffer - w->remaining);
}

static int flush(struct writer *w) {
  size_t used = sizeof w->buffer - w->remaining;
  if (used && write(w->fd, w->buffer, used) != (ssize_t)used)
    return -1;
  w->remaining = sizeof w->buffer;
  return 0;
}

static int put(struct writer *w, const char *data, size_t len) {
  while (len > 0) {
    size_t room = w->remaining < len ? w->remaining : len;
    memcpy(buffer_position(w), data, room);
    w->remaining -= room;
    data += room;
    len -= room;
    if (w->remaining == 0 && flush(w) != 0)
      return -1;
  }
  return 0;
}

static void copy_stream(void) {
  struct writer w;
  char block[1024];
  w.fd = 1;
  w.remaining = sizeof w.buffer;
  for (;;) {
    ssize_t n = read(0, block, sizeof block);
    if (n <= 0)
      break;
    if (put(&w, block, (size_t)n) != 0)
      return;
  }
  flush(&w);
}

static void pad_archive(struct writer *w, int fd) {
  ssize_t n = read(fd, buffer_position(w), w->remaining);
  if (n <= 0)
    return;
  w->remaining -= (size_t)n;
  size_t used = sizeof w->buffer - w->remaining;
  if (used % 512 != 0) {
    size_t pad = 512 - used % 512;
    if (pad > w->remaining)
      pad = w->remaining;
    memset(buffer_position(w), 0, pad);
    w->remaining -= pad;
  }
}

int main(int argc, char **argv) {
  char bom[3];
  static struct writer w;
  if (argc < 3)
    return 1;
  printf("%d %d\n", all_ones(), status_of(argc > 3));
  emit_bom(bom);
  convert_input();
  widths(argv[1]);
  consume(0);
  count_words();
  compare(argv[1], argv[2]);
  copy_stream();
  w.remaining = sizeof w.buffer;
  pad_archive(&w, 0);
  return 0;
}

/* a number put together from the bytes of a file */
unsigned read_u16(FILE *f) {
  unsigned char low, high;
  if (fread(&low, 1, 1, f) != 1 || fread(&high, 1, 1, f) != 1)
    return 0;
  return (unsigned short)((high << 8) + low);
}

unsigned read_u32(FILE *f) {
  unsigned char c[4];
  unsigned char c1, c2, c3, c4;
  if (fread(c, 1, 4, f) != 4)
    return 0;
  c1 = c[0];
  c2 = c[1];
  c3 = c[2];
  c4 = c[3];
  return (unsigned)(c4 << 24) + (unsigned)(c3 << 16) + (unsigned)(c2 << 8) + c1;
}

/* a code of one width, read as signed */
int signed_code(int extended) {
  unsigned code = extended ? 0xFFFFFF21u : 0xFFFFFF22u;
  return (int)code;
}
