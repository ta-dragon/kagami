
#define MAX_ITEMS 4096

struct item {
  int id;
  double weight;
};

/* 45: allocation checked against a maximum */
static struct item *make_items(const char *arg, int *n_out) {
  int n = atoi(arg);
  if (n <= 0 || n > MAX_ITEMS)
    return NULL;
  struct item *items = malloc((size_t)n * sizeof *items);
  if (!items)
    return NULL;
  for (int i = 0; i < n; i++) {
    items[i].id = i;
    items[i].weight = 0;
  }
  *n_out = n;
  return items;
}

/* 46: SIZE_MAX / n */
static void *alloc_array(size_t n, size_t size) {
  if (size != 0 && n > SIZE_MAX / size)
    return NULL;
  return malloc(n * size);
}

/* 47: the reader of a length-prefixed record */
static unsigned char *read_record(FILE *f, uint32_t *len_out) {
  uint32_t len;
  if (fread(&len, sizeof len, 1, f) != 1)
    return NULL;
  if (len == 0 || len > (1u << 20))
    return NULL;
  unsigned char *data = malloc(len);
  if (!data)
    return NULL;
  if (fread(data, 1, len, f) != len) {
    free(data);
    return NULL;
  }
  *len_out = len;
  return data;
}

/* 48: network length checked before use */
static int receive(int fd) {
  char payload[512];
  uint16_t size;
  if (recv(fd, &size, sizeof size, 0) != sizeof size)
    return -1;
  if (size > sizeof payload)
    return -1;
  ssize_t got = recv(fd, payload, size, 0);
  if (got < 0)
    return -1;
  return (int)got;
}

/* 49: read() result bounds the terminator */
static void slurp(int fd) {
  char buf[256];
  ssize_t n = read(fd, buf, sizeof buf - 1);
  if (n < 0)
    return;
  buf[n] = '\0';
  puts(buf);
}

/* 50: count times size with a cap on both */
static void grid(void) {
  unsigned w, h;
  if (scanf("%u %u", &w, &h) != 2)
    return;
  if (w == 0 || h == 0 || w > 1024 || h > 1024)
    return;
  unsigned char *cells = calloc(w, h);
  if (!cells)
    return;
  for (unsigned y = 0; y < h; y++)
    cells[y * w] = 1;
  printf("%d\n", cells[0]);
  free(cells);
}

/* 51: grow a buffer, guarded doubling */
static char *read_all(FILE *f, size_t *len_out) {
  size_t cap = 64, len = 0;
  char *buf = malloc(cap);
  if (!buf)
    return NULL;
  int c;
  while ((c = fgetc(f)) != EOF) {
    if (len + 1 >= cap) {
      if (cap > SIZE_MAX / 2) {
        free(buf);
        return NULL;
      }
      cap *= 2;
      char *bigger = realloc(buf, cap);
      if (!bigger) {
        free(buf);
        return NULL;
      }
      buf = bigger;
    }
    buf[len++] = (char)c;
  }
  buf[len] = '\0';
  *len_out = len;
  return buf;
}

/* 52: goto fail */
static int load(const char *path) {
  int rc = -1;
  FILE *f = fopen(path, "rb");
  unsigned char *table = NULL;
  unsigned count;
  if (!f)
    return -1;
  if (fread(&count, sizeof count, 1, f) != 1)
    goto out;
  if (count > 256)
    goto out;
  table = malloc(count * 8u + 1);
  if (!table)
    goto out;
  if (fread(table, 8, count, f) != count)
    goto out;
  rc = (int)count;
out:
  free(table);
  fclose(f);
  return rc;
}

/* 53: stack array sized by a checked number */
static void small_sum(const char *arg) {
  int n = atoi(arg);
  if (n < 1 || n > 64)
    return;
  int values[n];
  long total = 0;
  for (int i = 0; i < n; i++)
    values[i] = i;
  for (int i = 0; i < n; i++)
    total += values[i];
  printf("%ld\n", total);
}

/* 54: repeated a checked number of times */
static void blink(const char *arg) {
  long times = strtol(arg, NULL, 10);
  if (times < 0 || times > 100)
    times = 1;
  for (long i = 0; i < times; i++) {
    puts("*");
    sleep(1);
  }
}

/* 55: a delay limited before sleep */
static void wait_for(void) {
  const char *env = getenv("DELAY");
  unsigned delay = env ? (unsigned)strtoul(env, NULL, 10) : 1u;
  if (delay > 30)
    delay = 30;
  sleep(delay);
}

/* 56: loop limited by the array as well */
static void fill(void) {
  int data[32];
  int n;
  if (scanf("%d", &n) != 1)
    return;
  int i;
  for (i = 0; i < n && i < 32; i++)
    data[i] = i * 2;
  if (i > 0)
    printf("%d\n", data[i - 1]);
}

/* 57: halving ends */
static unsigned bit_length(unsigned long a) {
  unsigned l = 0;
  for (; a > 1; l++)
    a >>= 1;
  return l;
}

/* 58: digits by division */
static void print_binary(void) {
  unsigned v;
  char out[33];
  int pos = 32;
  if (scanf("%u", &v) != 1)
    return;
  out[pos] = '\0';
  do {
    out[--pos] = (char)('0' + v % 2);
    v /= 2;
  } while (v != 0 && pos > 0);
  puts(out + pos);
}

/* 59: until end of input */
static void line_numbers(void) {
  char line[256];
  int number = 0;
  while (fgets(line, sizeof line, stdin) != NULL) {
    if (number == INT_MAX)
      break;
    number++;
    printf("%d: %s", number, line);
  }
}

int main(int argc, char **argv) {
  int n = 0;
  size_t len = 0;
  uint32_t rec = 0;
  if (argc < 2)
    return 1;
  struct item *items = make_items(argv[1], &n);
  free(items);
  void *a = alloc_array(strtoul(argv[1], NULL, 10), 16);
  free(a);
  unsigned char *r = read_record(stdin, &rec);
  free(r);
  printf("%d\n", receive(0));
  slurp(0);
  grid();
  char *all = read_all(stdin, &len);
  free(all);
  printf("%d\n", load(argv[1]));
  small_sum(argv[1]);
  blink(argv[1]);
  wait_for();
  fill();
  printf("%u\n", bit_length(strtoul(argv[1], NULL, 10)));
  print_binary();
  line_numbers();
  return 0;
}
