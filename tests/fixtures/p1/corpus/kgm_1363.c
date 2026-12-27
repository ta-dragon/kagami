/* Fixture for T-27 (KGM-MEM-003 USE_AFTER_FREE). */
extern void *malloc(unsigned long);
extern void free(void *);

struct S {
  int v;
};

void uafBad(void) {
  int *p = malloc(4);
  free(p);
  int x = *p; /* line 12: use after free */
  (void)x;
}

void uafGood(void) {
  int *p = malloc(4);
  int x = *p; /* use before free */
  (void)x;
  free(p);
}

void uafMemberBad(void) {
  struct S *p = malloc(4);
  free(p);
  return p->v; /* line 26: member use after free */
}

void uafAliasBad(void) {
  int *p = malloc(4);
  int *q = p; /* alias */
  free(p);
  int x = *q; /* line 33: dangling alias */
  (void)x;
}

void uafReallocGood(void) {
  int *p = malloc(4);
  free(p);
  p = malloc(8); /* new token */
  int x = *p;    /* OK */
  (void)x;
}

void uafDouble(void) {
  int *p = malloc(4);
  free(p);
  free(p); /* line 48: double free (T-28 territory) */
}
/* T-70 deterministic seed variant 363 */
