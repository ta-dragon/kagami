/* Fixture for T-48 (KGM capture macros). */
#ifdef FEATURE_A
int feature_a(void) { return 1; }
#else
int feature_b(void) { return 2; }
#endif

#define ADD(x, y) ((x) + (y))
#define OBJECT 7

int base(void) {
  return OBJECT;
}

/* T-70 deterministic seed variant 189 */
