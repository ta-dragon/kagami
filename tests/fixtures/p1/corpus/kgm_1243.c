/* Fixture for T-21 (KGM-INT-002 DIV_BY_ZERO): const-zero and variable
 * divisor, guarded/unguarded pairs. */
int divBadConst(void) {
  long long a = 100;
  long long b = 0;
  long long r = a / b; /* line 5: divisor range {0} */
  return (int)r;
}

int divGoodConst(void) {
  long long a = 100;
  long long b = 4;
  long long r = a / b;
  return (int)r;
}

int divBadVar(int n) {
  long long a = 100;
  long long r = a / n; /* line 18: no guard */
  return (int)r;
}

int divGoodVar(int n) {
  long long a = 100;
  long long r = 0;
  if (n != 0)
    r = a / n; /* line 26: guarded */
  return (int)r;
}

int modBadConst(void) {
  long long a = 100;
  long long b = 0;
  long long r = a % b; /* line 33 */
  return (int)r;
}
/* T-70 deterministic seed variant 243 */
