/* Fixture for T-06 (lvalue/rvalue model): one expression shape per
 * function, returned directly so the test can grab Return's operand. */
struct S {
  int x;
};

int litfn(void) { return 42; }

int symfn(int a) { return a; }

int binop(int a, int b) { return a + b; }

int unop(int a) { return -a; }

double castfn(int a) { return (double)a; }

int derefff(int *p) { return *p; }

int indexfn(int *p, int i) { return p[i]; }

int memberfn(struct S *s) { return s->x; }

int assignfn(int *p, int v) { return (*p = v); }

/* T-70 deterministic seed variant 308 */
