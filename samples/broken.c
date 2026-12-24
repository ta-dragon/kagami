/* KAGAMI Phase 0 sample: intentionally broken code (error recovery).
 * Expected: diagnostics (unknown type, undeclared functions/variables),
 * but the TU must still parse with KeepGoing and produce partial IR.
 */

int helper(int);            /* declared, never defined */

Widget make_thing(void);    /* unknown type 'Widget' */

int broken(int n) {
  return helper(n) + missing_fn(n) + n * undefined_var;
}

int fact2(int n) {
  int r = 1;
  while (n > 1) {
    r *= n;
    n -= 1;
  }
  return r;
}