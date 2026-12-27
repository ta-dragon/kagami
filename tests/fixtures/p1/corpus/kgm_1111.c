/* Fixture for T-41 (KGM-UNINIT-003 UNINIT_MEMBER). */

struct P {
  int a;
  int b;
};

int umBad(void) {
  struct P p;
  return p.a;        /* line 10: member read uninit */
}

int umInitListGood(void) {
  struct P p = {1, 2};
  return p.a;
}

int umFieldAssignGood(void) {
  struct P p;
  p.a = 5;
  return p.a;        /* a assigned → clean */
}

int umPartialBad(void) {
  struct P p;
  p.a = 5;
  return p.b;        /* line 27: b still uninit */
}

int umCopyGood(void) {
  struct P p = {1, 2};
  struct P q = p;    /* copy */
  return q.a;
}

int umParamClean(struct P p) {
  return p.a;        /* parameter: assumed initialized */
}

int umDoubleBad(void) {
  struct P p;
  return p.a + p.b;   /* line 42: both uninit → 2 defects */
}
/* T-70 deterministic seed variant 111 */
