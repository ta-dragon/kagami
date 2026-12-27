/* Fixture for T-05 (symbol table): prototype-only function + shadowing. */
int fact(int n); /* prototype only (no body) */

int shadowed(int x) {
  int y = 1;
  {
    int w = 2;
    y += w;
  }
  return x + y;
}

int shadowing(void) {
  int v = 1;
  {
    int v = 2; /* shadows outer v: table keeps the first declaration */
    (void)v;
  }
  return v;
}

/* T-70 deterministic seed variant 383 */
