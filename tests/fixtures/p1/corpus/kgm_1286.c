/* Fixture for T-26 (KGM-MEM-001 LEAK): bad/good pairs. */
extern void *malloc(unsigned long);
extern void *realloc(void *, unsigned long);
extern void free(void *);

void leakBad(void) {
  int *p = malloc(4); /* line 7: never freed */
  int x = *p;
  (void)x;
}

void leakGood(void) {
  int *p = malloc(4);
  int x = *p;
  (void)x;
  free(p);
}

void leakReassign(void) {
  int *p = malloc(4); /* line 20: leaks (reassigned) */
  p = malloc(8);      /* line 21: leaks (never freed) */
}

void leakBranchGood(int n) {
  int *p = malloc(4);
  if (n > 0)
    free(p); /* freeing path exists */
}

void leakAliasGood(void) {
  int *p = malloc(4);
  int *q = p; /* alias */
  free(q);    /* freed through the alias */
}

void leakNullBad(void) {
  int *p = malloc(4); /* line 37: nulled without free */
  p = 0;
}

void leakReallocGood(void) {
  int *p = malloc(4);
  p = realloc(p, 8); /* old block consumed by realloc */
  free(p);
}
/* T-70 deterministic seed variant 286 */
