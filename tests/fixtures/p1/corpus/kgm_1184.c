/* Fixture for T-38 (KGM-BUF-003 OFF_BY_ONE). */

int obeLeBad(void) {
  int buf[8];
  int i;
  for (i = 0; i <= 8; i++) {   /* line 6: <= len → one too many */
    buf[i] = i;
  }
  return 0;
}

int obeLtGood(void) {
  int buf[8];
  int i;
  for (i = 0; i < 8; i++) {
    buf[i] = i;
  }
  return 0;
}

int obeLeMinusOneGood(void) {
  int buf[8];
  int len = 8;
  int i;
  for (i = 0; i <= len - 1; i++) {   /* line 25: <= len-1 → correct */
    buf[i] = i;
  }
  return 0;
}

int obeLtMinusOneBad(void) {
  int buf[8];
  int len = 8;
  int i;
  for (i = 0; i < len - 1; i++) {    /* line 35: < len-1 → one too few */
    buf[i] = i;
  }
  return 0;
}

int obeBoundOnlyBad(void) {
  int buf[8];
  int i;
  int sum = 0;
  for (i = 0; i <= 8; i++) {   /* line 45: bound only (no subscript) */
    sum += i;
  }
  return sum;
}
/* T-70 deterministic seed variant 184 */
