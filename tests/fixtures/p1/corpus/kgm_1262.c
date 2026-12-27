/* Fixture for T-40 (KGM-INT-005 SHIFT_PROBLEM). */

int shiftBigBad(void) {
  int x = 1;
  return x << 64;      /* line 5: 64 >= 32 */
}

int shiftBigGood(void) {
  int x = 1;
  return x << 3;
}

int shiftNegBad(void) {
  int x = 1;
  int n = -1;
  return x << n;       /* line 16: negative shift */
}

int shiftAssignBad(void) {
  int x = 1;
  x <<= 40;            /* line 21: 40 >= 32 */
  return x;
}

int shiftRangeCopyBad(void) {
  int x = 1;
  int a = 0;
  int b = 40;
  a = b;               /* range copy [40, 40] */
  return x << a;       /* line 30: 40 >= 32 via copy */
}

int shiftUntrackedClean(int n) {
  int x = 1;
  return x << n;       /* untracked → silent */
}
/* T-70 deterministic seed variant 262 */
