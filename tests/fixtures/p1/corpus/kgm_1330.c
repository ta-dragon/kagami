/* Fixture for T-32 (KGM-BUF-002 BACKWARD_BUFFER_OVERFLOW). */

int bwdBad(void) {
  int buf[8];
  int i;
  for (i = 0; i >= -1; i--) {   /* line 6: >= -1 bound */
    buf[i] = i;                 /* line 7: buf[-1] before start */
  }
  return 0;
}

int bwdGood(void) {
  int buf[8];
  int i;
  for (i = 0; i >= 0; i--) {
    buf[i] = i;
  }
  return 0;
}

int bwdStraightBad(void) {
  int buf[4];
  int i = -1;
  buf[i] = 0;      /* line 24: negative index */
  return 0;
}

int bwdStraightGood(void) {
  int buf[4];
  int i = 0;
  buf[i] = 0;
  return 0;
}

int bwdForwardSilent(void) {
  int buf[8];
  int i;
  for (i = 0; i < 8; i++) {
    buf[i] = i;
  }
  return 0;
}

int bwdExitBad(void) {
  int buf[8];
  int i;
  for (i = 0; i >= 0; i--) {
    buf[i] = i;         /* in-loop 0..0: clean */
  }
  return buf[i];       /* line 50: exit i = -1 */
}
/* T-70 deterministic seed variant 330 */
