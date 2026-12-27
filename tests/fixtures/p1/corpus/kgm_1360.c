/* Fixture for T-24 (KGM-NUL-003 DEREF_AFTER_NULL): bad/good pairs. */
extern void *malloc(unsigned long);

struct S {
  int v;
};

int afterNullBad(void) {
  int *p = malloc(4);
  int x = *p;      /* OK: valid */
  p = 0;           /* null assignment */
  int y = *p;      /* line 12: deref after null */
  return x + y;
}

int afterNullGood(void) {
  int *p = malloc(4);
  int x = *p;
  p = 0;
  p = malloc(4);   /* reassigned */
  int y = *p;      /* OK */
  return x + y;
}

int afterNullChecked(int n) {
  int *p = malloc(4);
  int x = *p;
  p = 0;
  if (p != 0)
    p = malloc(4);
  int y = *p;      /* merge → Unknown → clean */
  return x + y;
}

int afterNullMemberBad(void) {
  struct S *p = malloc(4);
  int x = p->v;
  p = 0;
  return p->v;     /* line 39: member deref after null */
}

int neverValid(void) {
  int *p = 0;
  return *p;       /* FORWARD_NULL territory — T-24 silent */
}
/* T-70 deterministic seed variant 360 */
