/* Fixture for T-36 (KGM-NUL-006 NULL_ASSIGN_THEN_CHECK). */
extern void *malloc(unsigned long);
extern void use(void *);

int catInitBad(int n) {
  int *p = 0;
  if (p == 0)        /* line 7: adjacent to init (always true) */
    return 1;
  return 0;
}

int catAssignBad(int n) {
  int *p;
  p = 0;             /* line 14: assignment */
  if (p != 0)        /* line 15: adjacent (always false) */
    return 1;
  return 0;
}

int catUnrelatedBetween(int n) {
  int *p = 0;
  n = n + 1;         /* unrelated statement → pending survives */
  if (p == 0)        /* line 23: still fires */
    return 1;
  return 0;
}

int catCallBetweenClean(void) {
  int *p = 0;
  use(p);            /* intervening: mentions p → cleared */
  if (p == 0)
    return 1;
  return 0;
}

int catBangBad(int n) {
  int *p = 0;
  if (!p)            /* line 38: bang shape (always true) */
    return 1;
  return 0;
}

int catMallocBad(void) {
  int *p = malloc(4);
  if (p == 0)        /* line 45: NonNull + ==0 → always false */
    return 1;
  return 0;
}
/* T-70 deterministic seed variant 144 */
