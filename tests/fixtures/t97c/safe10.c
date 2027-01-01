/* Parsers of decimal numbers which stop before the number gets too large. */
static int saturating(const char *start, const char *end) {
  int n = 0;
  while (start < end) {
    if (*start < '0' || *start > '9')
      return 0;
    if (n > (INT_MAX / 10) || (n == INT_MAX / 10 && (*start - '0') > INT_MAX % 10)) {
      n = INT_MAX;
    } else {
      n *= 10;
      n += *start - '0';
    }
    start++;
  }
  return n;
}

static int room_for_digit(const char *s) {
  int n = 0;
  for (; *s >= '0' && *s <= '9'; s++) {
    int d = *s - '0';
    if (n > (INT_MAX - d) / 10)
      return -1;
    n = n * 10 + d;
  }
  return n;
}

static int stop_early(const char *s) {
  int n = 0;
  for (; isdigit(*s); s++) {
    if (n >= INT_MAX / 10)
      return -1;
    n = n * 10 + (*s - '0');
  }
  return n;
}

int main(int argc, char **argv) {
  const char *s = argc > 1 ? argv[1] : "0";
  printf("%d %d %d\n", saturating(s, s + strlen(s)), room_for_digit(s), stop_early(s));
  return 0;
}
