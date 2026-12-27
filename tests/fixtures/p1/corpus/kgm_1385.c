/* Fixture for T-09 (reachability): live paths, dead code after return,
 * goto back-edge + forward goto. */
int alive(int n) {
  if (n > 0)
    return 1;
  return 2;
}

int dead(void) {
  return 1;
  int x = 2; /* unreachable: no incoming CFG edge */
  return x;
}

int gotoMain(void) {
  int i = 0;
loop:
  i++;
  if (i < 3)
    goto loop;
  goto done;
done:
  return i;
}

/* T-70 deterministic seed variant 385 */
