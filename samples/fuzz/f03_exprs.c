/* KAGAMI fuzz seed — expression torture: operator precedence, comma,
 * ternary chains, deep nesting, post-inc/dec, casts, sizeof. */

int side(int x) { return x + 1; }

int exprs(int a, int b) {
  int r = 0;

  r += a + b * a - b / a % b;
  r += (a + b) * (a - b) / ((a + b) - (a - b) + 1);
  r += a << 2 | b >> 3 & 0xFF;
  r += (a < b) + (a > b) * 2 + (a == b) * 3;
  r += a && b || !a;
  r += ~a ^ ~b & (a | b);
  r += -a + (-b);
  r += *(&a);
  r += sizeof(int) + sizeof(a + b) + sizeof(char *);
  r += (int)(double)a;
  r += a ? b : (b ? a : -a);
  r += a ? b : 0 ? 1 : 2 : a > b ? a : b;
  r += (r = a, r = b, r);
  r += a++ + ++b + a-- - --b;
  r += side(a), side(b);

  int arr[4] = {0, 1, 2, 3};
  int *p = arr;
  r += p[2] + *(p + 3) + (*p)++;
  r += sizeof(arr) / sizeof(arr[0]);

  return r;
}

unsigned mix(unsigned x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x;
}

int main(void) {
  int r = exprs(7, 3);
  unsigned u = mix((unsigned)r);
  return (int)(u & 0xFFFF) + r;
}