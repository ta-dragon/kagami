/* Fixture for T-17 (interprocedural v0): return propagation, out
 * args, cycle guard. */
int plus(int a) {
  return a + 1;
}

int useConst(void) {
  return plus(3);
}

int useRet(int a) {
  return plus(a);
}

void setP(int *p) {
  *p = 42;
}

int outArg(void) {
  int x = 0;
  setP(&x);
  return x;
}

/* Mutual recursion: summary evaluation must stay single-level. */
int cycleB(int a);

int cycleA(int a) {
  return cycleB(a);
}

int cycleB(int a) {
  return cycleA(a);
}
/* T-70 deterministic seed variant 278 */
