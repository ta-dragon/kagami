/* Fixture for T-35 (KGM-NUL-005 COMPARE_BEFORE_ASSIGN). */

int cmpBad(int n) {
  int *p;
  if (p == 0)        /* line 5: NULL compare before assign */
    return 1;
  p = &n;
  return 0;
}

int cmpGood(int n) {
  int *p = &n;
  if (p == 0)
    return 1;
  return 0;
}

int cmpNotEqBad(int n) {
  int *p;
  if (p != 0)        /* line 20: same shape */
    return 1;
  p = &n;
  return 0;
}

int cmpBangBad(int n) {
  int *p;
  if (!p)            /* line 28: bang shape */
    return 1;
  p = &n;
  return 0;
}

int cmpAfterAssignClean(int n) {
  int *p;
  p = &n;
  if (p == 0)        /* assigned first → clean */
    return 1;
  return 0;
}

int cmpCondBranchBad(int n) {
  int *p;
  if (n)
    p = &n;
  if (p == 0)        /* line 46: no-else → maybe uninit */
    return 1;
  return 0;
}
/* T-70 deterministic seed variant 219 */
