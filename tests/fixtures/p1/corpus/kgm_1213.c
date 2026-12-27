/* Fixture for T-29 (KGM-UNINIT-001 UNINIT_SCALAR). */

int uninitBad(void) {
  int x;
  return x; /* line 5: read of uninitialized */
}

int uninitGood(void) {
  int x = 0;
  return x;
}

int uninitAssignGood(void) {
  int x;
  x = 5; /* assigned before read */
  return x;
}

int uninitCondBad(int flag) {
  int x;
  if (flag)
    x = 1;
  return x; /* line 23: no-else ↁEmaybe uninit */
}

int uninitCondGood(int flag) {
  int x;
  if (flag)
    x = 1;
  else
    x = 2;
  return x; /* both branches assign ↁEclean */
}

int helper(int a) {
  return a;
}

int uninitArgBad(void) {
  int x;
  return helper(x); /* line 41: read as argument */
}

int uninitCompoundBad(void) {
  int x;
  x += 1; /* line 46: compound assign reads x */
  return x;
}

int uninitParamClean(int n) {
  return n; /* param: initialized */
}
/* T-70 deterministic seed variant 213 */
