/* Fixture for T-22 (KGM-NUL-001 FORWARD_NULL): bad/good pairs. */
extern void *malloc(unsigned long);

struct S {
  int v;
};

int nullBad(void) {
  int *p = 0;
  int x = *p; /* line 10: deref of null */
  return x;
}

int nullGood(int n) {
  int *p = 0;
  if (n > 0)
    p = malloc(4);
  if (p != 0)
    return *p; /* line 19: checked */
  return 0;
}

int nullMemberBad(void) {
  struct S *p = 0;
  return p->v; /* line 25: member deref */
}

int nullGuard(int n) {
  int *p = 0;
  if (n == 0)
    return 0;
  p = malloc(4);
  return *p; /* clean: malloc summary */
}
/* T-70 deterministic seed variant 282 */
