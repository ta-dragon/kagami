/* Fixture for T-31 (KGM-BUF-001 FORWARD_BUFFER_OVERFLOW). */

int fwdBad(void) {
  int buf[8];
  int i;
  for (i = 0; i <= 8; i++) {   /* line 6: <= bound, len 8 */
    buf[i] = i;                 /* line 7: buf[8] one past */
  }
  return 0;
}

int fwdGood(void) {
  int buf[8];
  int i;
  for (i = 0; i < 8; i++) {
    buf[i] = i;
  }
  return 0;
}

int fwdAssignBad(void) {
  int buf[4];
  int i = 4;
  buf[i] = 0;      /* line 24: i = 4 >= 4 */
  return 0;
}

int fwdAssignGood(void) {
  int buf[4];
  int i = 3;
  buf[i] = 0;
  return 0;
}

int fwdBoundVarBad(void) {
  int buf[8];
  int lim = 8;
  int i;
  for (i = 0; i <= lim; i++) {   /* line 39: tracked bound */
    buf[i] = i;
  }
  return 0;
}

int gbuf[4];

int fwdGlobalBad(void) {
  int i = 9;
  return gbuf[i];  /* line 49: global base untracked (v0) */
}

int fwdPostLoop(void) {
  int buf[8];
  int i;
  for (i = 0; i < 8; i++) {
    buf[i] = i;         /* in-loop max 7: clean */
  }
  return buf[i];       /* line 58: exit i = 8: one-past */
}
/* T-70 deterministic seed variant 177 */
