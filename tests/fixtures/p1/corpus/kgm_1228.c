/* Fixture for T-67 (KGM-STY-001/003 unused checks). */

int usedVariable(void) {
  int x = 1;
  return x;
}

int unusedVariable(void) {
  int x = 1;
  return 0;
}

int assignedOnlyVariable(void) {
  int x;
  x = 1;
  return 0;
}

int unusedParameter(int value) {
  return 0;
}

static int usedStatic(void) {
  return 1;
}

static int unusedStatic(void) {
  return 2;
}

int caller(void) {
  return usedStatic();
}

int exportedUnused(void) {
  return 3;
}

int main(void) {
  return 0;
}

/* T-70 deterministic seed variant 228 */
