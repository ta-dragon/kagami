/* Fixture for T-42 (KGM-LOG-005 SELF_ASSIGNMENT). */

struct S {
  int v;
};

int saBad(void) {
  int x = 1;
  x = x;         /* line 9: self-assignment */
  return x;
}

int saGood(void) {
  int x = 1;
  x = 2;
  return x;
}

int saCastSelfBad(void) {
  int x = 1;
  x = (int)x;    /* line 21: self-assignment via cast wrapper */
  return x;
}

int saAliasBad(int n) {
  int y;
  y = n;
  y = y;         /* line 28: self-assignment */
  return y;
}

int saCompoundClean(void) {
  int x = 1;
  x += x;        /* read-modify-write, not pure self-assign */
  return x;
}

int saMemberSilent(void) {
  struct S s;
  s.v = s.v;     /* member self-assign: v0 silent */
  return 0;
}
/* T-70 deterministic seed variant 302 */
