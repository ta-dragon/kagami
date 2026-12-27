/* Fixture for T-23 (KGM-NUL-002 NULL_RETURNS): caller unchecked vs
 * checked. */
static int gv = 0;

int *findIt(int n) {
  if (n > 0)
    return &gv;
  return 0; /* null-returning function */
}

int nullRetBad(void) {
  int *p = findIt(0);
  return *p; /* line 12: deref, no check */
}

int nullRetGood(void) {
  int *p = findIt(0);
  if (p != 0)
    return *p; /* line 18: checked */
  return 0;
}
/* T-70 deterministic seed variant 245 */
