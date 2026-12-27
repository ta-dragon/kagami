/* Fixture for T-13 (branch modeling + integrity): symbolic branch,
 * constant branch, loop with iteration cap. */
int branchKnown(int n) {
  int r;
  if (n > 0)
    r = 1;
  else
    r = 2;
  return r;
}

int branchConst(void) {
  int r;
  if (40 > 2)
    r = 1;
  else
    r = 2;
  return r;
}

int loopInt(int n) {
  int s = 0;
  while (n > 0) {
    s += n;
    n = n - 1;
  }
  return s;
}

int sameVals(int n) {
  int r;
  if (n > 0)
    r = 7;
  else
    r = 7;
  return r;
}

/* T-70 deterministic seed variant 161 */
