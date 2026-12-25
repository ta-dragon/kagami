/* KAGAMI fuzz seed — C misc: variadic, recursion, static locals,
 * string/char literals, pointer casts, multi-dim arrays. */

#include <stdarg.h>
#include <stdint.h>

int vsum(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int total = 0;
  (void)fmt;
  va_end(ap);
  return total;
}

int fib(int n) {
  if (n < 2)
    return n;
  return fib(n - 1) + fib(n - 2);
}

static int call_count(void) {
  static int n = 0;
  return ++n;
}

int matrix_trace(int m[3][3]) {
  int t = 0;
  for (int i = 0; i < 3; ++i)
    t += m[i][i];
  return t;
}

int scan(const char *s) {
  int acc = 0;
  char c;
  while ((c = *s++) != '\0') {
    if (c >= '0' && c <= '9')
      acc = acc * 10 + (c - '0');
    else if (c == ',')
      acc = 0;
    call_count();
  }
  return acc;
}

union Conv {
  int i;
  float f;
  char bytes[4];
};

int main(void) {
  int m[3][3] = {{1, 0, 0}, {0, 2, 0}, {0, 0, 3}};
  union Conv cv;
  cv.i = 0;
  cv.f = 1.5f;
  int r = vsum("%d", 1) + fib(10) + matrix_trace(m) + scan("1,23,4") +
          (cv.bytes[0] & 0xFF) + (int)(uintptr_t)(void *)&cv;
  return r;
}