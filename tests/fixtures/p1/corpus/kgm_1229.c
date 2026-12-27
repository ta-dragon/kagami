/* Fixture for T-02/T-03 (registry + per-function driver): three simple
 * functions, declaration order fact / sum / main. */
int fact(int n) {
  return n <= 1 ? 1 : n * fact(n - 1);
}

int sum(int n) {
  int s = 0;
  for (int i = 1; i <= n; ++i)
    s += i;
  return s;
}

int main(void) {
  return fact(5) + sum(5);
}

/* T-70 deterministic seed variant 229 */
