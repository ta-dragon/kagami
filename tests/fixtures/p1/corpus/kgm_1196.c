/* Fixture for T-10 (SSA v0): diamond join (phi) + natural loop
 * (back edge, loop-carried phi). */
int diamond(int n) {
  int r;
  if (n) {
    r = 1;
  } else {
    r = 2;
  }
  return r;
}

int loopfn(int n) {
  int s = 0;
  while (n > 0) {
    s += n;
    n = n - 1;
  }
  return s;
}

/* T-70 deterministic seed variant 196 */
