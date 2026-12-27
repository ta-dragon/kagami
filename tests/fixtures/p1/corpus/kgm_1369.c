/* Fixture for T-33 (KGM-LOG-001 DEAD_CODE). */

int dcAfterReturn(void) {
  int x = 1;
  return x;
  int y = 2;      /* line 6: dead after return */
  return y;
}

int dcClean(void) {
  int x = 1;
  return x;
}

int dcGotoBad(int n) {
  goto done;
  n = 5;          /* line 17: dead (goto skips) */
done:
  return n;
}

int dcGotoGood(int n) {
  if (n)
    goto done;
  n = 5;
done:
  return n;
}

int dcUnreachableCond(int n) {
  if (n)
    return 1;
  else
    return 2;
  int z = 3;   /* line 35: after if/else both return */
  return z;
}
/* T-70 deterministic seed variant 369 */
