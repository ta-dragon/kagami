/* Fixture for T-19 (range propagation): constant inc/dec chain. */
int incConst(void) {
  int c = 41;
  c++;
  int d = c--;
  return d; /* d = 42, c back to 41 */
}
/* T-70 deterministic seed variant 127 */
