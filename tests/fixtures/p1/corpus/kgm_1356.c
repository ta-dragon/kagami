/* Fixture for T-20 (KGM-INT-001 INTEGER_OVERFLOW): bad/good pair. */
int ovfBad(void) {
  long long a = 4611686018427387904LL; /* 2^62 */
  long long b = a * 2;                 /* overflow: 2^63 */
  return (int)b;
}

int ovfGood(void) {
  long long a = 1000;
  long long b = a * 2; /* fine */
  return (int)b;
}

int subOvf(void) {
  long long a = -9223372036854775807LL - 1; /* LLONG_MIN */
  long long b = 0 - a;                      /* overflow */
  return (int)b;
}

int negOvf(void) {
  long long a = -9223372036854775807LL - 1; /* LLONG_MIN */
  long long b = -a;                         /* overflow */
  return (int)b;
}

int mulParam(int n) {
  return n * n; /* param range unknown → no report (v0) */
}
/* T-70 deterministic seed variant 356 */
