/* Fixture for T-39 (KGM-INT-003 TRUNCATED_CONVERSION). */

int truncCharBad(void) {
  int x = 300;
  char c = (char)x;      /* line 5: 300 > 127 → truncated */
  return c;
}

int truncCharGood(void) {
  int x = 100;
  char c = (char)x;
  return c;
}

int truncShortBad(void) {
  int x = 40000;
  short s = (short)x;    /* line 17: 40000 > 32767 */
  return s;
}

int truncUCharBad(void) {
  int x = -1;
  unsigned char u = (unsigned char)x;   /* line 23: -1 < 0 */
  return u;
}

int truncUCharGood(void) {
  int x = 200;
  unsigned char u = (unsigned char)x;
  return u;
}

int truncUntrackedClean(int n) {
  int y = (char)n;       /* untracked range → silent */
  return y;
}
/* T-70 deterministic seed variant 375 */
