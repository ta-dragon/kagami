/* KAGAMI Phase 0 sample: C basics.
 * Covers: functions, params, while, for, if/else-if, switch (with
 * fallthrough), goto/label, arrays, pointers, init lists, sizeof.
 */

int add(int a, int b) {
  return a + b;
}

int fact(int n) {
  int r = 1;
  while (n > 1) {
    r *= n;
    n = n - 1;
  }
  return r;
}

int classify(int x) {
  int r = 0;
  switch (x) {
    case 0:
      r = 10;
      break;
    case 1:
      r = 20; /* fallthrough */
    case 2:
      r += 20;
      break;
    default:
      r = 30;
  }
  return r;
}

int main(void) {
  int v[4] = {1, 2, 3, 4};
  int *p = &v[0];
  int sz = (int)sizeof(v);
  int t = 0;
  int i;
  for (i = 0; i < 4; i++) {
    t += v[i];
  }
  t += *p;
  t += sz;
  if (t > 5) {
    t = 1;
  } else if (t > 2) {
    t = 2;
  }
  goto done;
done:
  return t;
}