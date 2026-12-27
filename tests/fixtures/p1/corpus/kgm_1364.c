/* Fixture for T-28 (KGM-MEM-004 DOUBLE_FREE). */
extern void *malloc(unsigned long);
extern void *realloc(void *, unsigned long);
extern void free(void *);

void dfBad(void) {
  int *p = malloc(4);
  free(p);
  free(p); /* line 9: double free */
}

void dfGood(void) {
  int *p = malloc(4);
  free(p); /* single free */
}

void dfAliasBad(void) {
  int *p = malloc(4);
  int *q = p; /* alias */
  free(p);
  free(q); /* line 21: double free via alias */
}

void dfReallocGood(void) {
  int *p = malloc(4);
  p = realloc(p, 8); /* old block consumed */
  free(p);           /* new token: single free */
}

void dfNullGood(void) {
  int *p = malloc(4);
  free(p);
  p = 0;
  free(p); /* free(NULL): no-op, not a double free */
}

void dfThreeBad(void) {
  int *p = malloc(4);
  free(p);
  free(p); /* line 40: second */
  free(p); /* line 41: third */
}
/* T-70 deterministic seed variant 364 */
