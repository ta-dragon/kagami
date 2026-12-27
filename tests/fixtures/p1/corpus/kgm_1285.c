/* Fixture for T-25 (KGM-NUL-004 NULL_ARITH): bad/good pairs. */
extern void *malloc(unsigned long);

int *arithBad(int n) {
  int *p = 0;
  return p + n; /* line 6: arithmetic on null */
}

int *arithGood(int n) {
  int *p = malloc(4);
  return p + n; /* non-null */
}

int *arithChecked(int n) {
  int *p = 0;
  if (p != 0)
    return p + n; /* checked → clean */
  return 0;
}

int *arithIncBad(void) {
  int *p = 0;
  p++; /* line 23: increment on null */
  return p;
}

int *subBad(int n) {
  int *p = 0;
  return p - n; /* line 29 */
}

int bothBad(int n) {
  int *p = 0;
  int q = *p;     /* line 34: NUL-001 territory */
  int *r = p + n; /* line 35: NUL-004 */
  return q;
}
/* T-70 deterministic seed variant 285 */
