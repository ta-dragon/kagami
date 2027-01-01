
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static int histogram[100];

/* 1: plain range check */
void count_score(void) {
  char line[32];
  if (!fgets(line, sizeof line, stdin))
    return;
  int score = atoi(line);
  if (score < 0 || score >= 100) {
    fputs("out of range\n", stderr);
    return;
  }
  histogram[score]++;
}

/* 2: unsigned, only the upper bound matters */
void count_unsigned(void) {
  unsigned v;
  if (scanf("%u", &v) == 1 && v < ARRAY_SIZE(histogram))
    histogram[v]++;
}

/* 3: clamp by hand */
void clamp_volume(const char *arg) {
  static const char *const bars[11] = {"",      "#",      "##",      "###",      "####",    "#####",
                                       "######", "#######", "########", "#########", "##########"};
  int level = atoi(arg);
  if (level < 0)
    level = 0;
  else if (level > 10)
    level = 10;
  puts(bars[level]);
}

/* 4: MIN macro bounds a copy */
void copy_name(void) {
  char name[16];
  const char *env = getenv("USER");
  if (!env)
    return;
  size_t n = MIN(strlen(env), sizeof name - 1);
  memcpy(name, env, n);
  name[n] = '\0';
  puts(name);
}

/* 5: MIN and MAX together */
void repeat_dots(void) {
  const char *env = getenv("DOTS");
  int n = env ? atoi(env) : 3;
  n = MAX(1, MIN(n, 40));
  char *buf = malloc((size_t)n + 1);
  if (!buf)
    return;
  memset(buf, '.', (size_t)n);
  buf[n] = '\0';
  puts(buf);
  free(buf);
}

/* 6: ternary clamp */
void pick_color(int argc, char **argv) {
  static const char *names[4] = {"red", "green", "blue", "black"};
  if (argc < 2)
    return;
  long i = strtol(argv[1], NULL, 10);
  i = i < 0 ? 0 : i;
  i = i > 3 ? 3 : i;
  puts(names[i]);
}

/* 7: modulo of an unsigned value */
void bucket(void) {
  unsigned long key;
  static unsigned hits[31];
  if (scanf("%lu", &key) != 1)
    return;
  hits[key % 31]++;
  printf("%u\n", hits[key % 31]);
}

/* 8: modulo of a signed value, negative corrected */
void rotate(void) {
  static const char wheel[8] = "abcdefgh";
  int step;
  if (scanf("%d", &step) != 1)
    return;
  int pos = step % 8;
  if (pos < 0)
    pos += 8;
  putchar(wheel[pos]);
}

/* 9: mask */
void hex_digit(void) {
  static const char digits[] = "0123456789abcdef";
  int c = getchar();
  if (c == EOF)
    return;
  putchar(digits[(c >> 4) & 0xf]);
  putchar(digits[c & 0x0f]);
}

/* 10: rand reduced with modulo */
void deal(void) {
  int deck[52];
  for (int i = 0; i < 52; i++)
    deck[i] = i;
  for (int i = 51; i > 0; i--) {
    int j = rand() % (i + 1);
    int t = deck[i];
    deck[i] = deck[j];
    deck[j] = t;
  }
  printf("%d\n", deck[0]);
}

/* 11: dice */
void dice(void) {
  int a = rand() % 6 + 1;
  int b = rand() % 6 + 1;
  printf("%d\n", a + b);
}

/* 12: switch keeps the known cases */
void menu(void) {
  static int totals[3];
  int choice;
  if (scanf("%d", &choice) != 1)
    return;
  switch (choice) {
  case 0:
  case 1:
  case 2:
    totals[choice]++;
    break;
  default:
    puts("unknown");
    break;
  }
}

/* 13: table lookup of a command */
void dispatch(void) {
  static const struct {
    const char *name;
    int cost;
  } table[] = {{"start", 3}, {"stop", 1}, {"status", 2}};
  char word[32];
  if (scanf("%31s", word) != 1)
    return;
  for (size_t i = 0; i < ARRAY_SIZE(table); i++) {
    if (strcmp(word, table[i].name) == 0) {
      printf("%s costs %d\n", table[i].name, table[i].cost);
      return;
    }
  }
  puts("no such command");
}

/* 14: character index through unsigned char */
void frequencies(void) {
  static unsigned long freq[UCHAR_MAX + 1];
  int c;
  while ((c = getchar()) != EOF)
    freq[(unsigned char)c]++;
  printf("%lu\n", freq['a']);
}

/* 15: two-sided check in one expression */
void set_slot(const char *a, const char *b) {
  static int slots[64];
  int idx = atoi(a);
  int val = atoi(b);
  if (idx >= 0 && idx < (int)ARRAY_SIZE(slots))
    slots[idx] = val;
  printf("%d\n", slots[0]);
}

/* 16: unsigned cast makes one comparison do for both */
void set_slot_u(const char *a) {
  static int slots[64];
  int idx = atoi(a);
  if ((unsigned)idx >= 64u)
    return;
  slots[idx] = 1;
  printf("%d\n", slots[idx]);
}

int main(int argc, char **argv) {
  if (argc < 3)
    return 1;
  count_score();
  count_unsigned();
  clamp_volume(argv[1]);
  copy_name();
  repeat_dots();
  pick_color(argc, argv);
  bucket();
  rotate();
  hex_digit();
  deal();
  dice();
  menu();
  dispatch();
  frequencies();
  set_slot(argv[1], argv[2]);
  set_slot_u(argv[2]);
  return 0;
}
