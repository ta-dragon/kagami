/* Fixture for T-12 (executor skeleton): straight-line constant folding
 * and symbolic propagation. */
int straightConst(int a) {
  int c = 40;
  int d = c + 2;
  return d;
}

int straightSym(int a) {
  int x = a + 1;
  return x;
}

/* T-70 deterministic seed variant 160 */
