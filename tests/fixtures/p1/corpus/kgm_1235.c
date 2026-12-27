/* Fixture for T-11 (definite assignment): all-paths assigned, never
 * assigned, conditionally assigned. */
int allPaths(int n) {
  int r;
  if (n > 0)
    r = 1;
  else
    r = 2;
  return r; /* assigned on every path → no uninit read */
}

int maybeUninit(void) {
  int r; /* no initializer, no assignment */
  return r; /* uninit read */
}

int condUninit(int n) {
  int r;
  if (n > 0)
    r = 1;
  return r; /* n <= 0 path reaches the read unassigned */
}

/* T-70 deterministic seed variant 235 */
