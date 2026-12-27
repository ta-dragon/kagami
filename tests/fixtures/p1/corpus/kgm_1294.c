/* Fixture for T-34 (KGM-LOG-002 DEAD_ERROR_CHECK). */
extern void *malloc(unsigned long);
extern int produce(int n);

int decNullFalse(void) {
  int *p = malloc(4);
  if (p == 0)          /* line 7: always false (p non-null) */
    return -1;
  return 0;
}

int decNullTrue(void) {
  int *p = 0;
  if (p == 0)         /* line 14: always true (p null) */
    return -1;
  return 0;
}

int decIntFalse(void) {
  int x = 3;
  if (x < 0)          /* line 21: always false ([3, 3] < 0) */
    return -1;
  return x;
}

int decIntTrue(void) {
  int x = 3;
  if (x >= 0)         /* line 28: always true */
    return x;
  return -1;
}

int decNonNullVacuous(void) {
  int *p = malloc(4);
  if (p != 0)         /* line 35: always true (vacuous) */
    return 0;
  return -1;
}

int decUntrackedClean(int n) {
  int rc = produce(n);
  if (rc < 0)         /* untracked → silent */
    return -1;
  return 0;
}
/* T-70 deterministic seed variant 294 */
