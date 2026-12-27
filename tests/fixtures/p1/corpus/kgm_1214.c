/* Fixture for T-30 (KGM-UNINIT-002 UNINIT_PTR). */
extern void *malloc(unsigned long);
extern void free(void *);

struct S { int v; };

int upBad(void) {
  int *p;
  int y = *p;      /* line 9: deref uninit */
  return y;
}

int upGood(void) {
  int x = 1;
  int *p = &x;
  int y = *p;       /* initialized */
  return y;
}

int upAssignGood(void) {
  int x = 1;
  int *p;
  p = &x;
  int y = *p;
  return y;
}

int upMemberBad(void) {
  struct S *p;
  return p->v;      /* line 30: member on uninit */
}

int upCondBad(int flag) {
  int x = 1;
  int *p;
  if (flag)
    p = &x;
  int y = *p;   /* line 38: no-else merge */
  return y;
}

int upCondGood(int flag) {
  int x = 1;
  int *p;
  if (flag)
    p = &x;
  else
    p = &x;
  int y = *p;
  return y;
}

void upFreeBad(void) {
  int *p;
  free(p);  /* line 55: free of uninit */
}

int upScalarPartition(void) {
  int x;
  return x;  /* scalar read: T-29 territory, UNINIT_PTR silent */
}
/* T-70 deterministic seed variant 214 */
