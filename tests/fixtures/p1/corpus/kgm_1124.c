/* Fixture for T-15 (call model v0): malloc token, abs folding,
 * unknown-callee rendering. */
extern void *malloc(unsigned long);
extern int abs(int x);
extern int mylen(int x);

void *allocFn(void) {
  void *p = malloc(16);
  return p;
}

int absConstFn(void) {
  int r = abs(-5);
  return r;
}

int absSymFn(int a) {
  int r = abs(a);
  return r;
}

int unknownFn(int a) {
  int r = mylen(a);
  return r;
}

/* T-70 deterministic seed variant 124 */
