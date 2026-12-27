/* Fixture for T-16 (memory model v0): field store/load, unset field,
 * free invalidation. */
extern void *malloc(unsigned long);
extern void free(void *);

struct S {
  int v;
  int w;
};

int memFieldStoreLoad(void) {
  struct S *p = malloc(16);
  p->v = 42;
  p->w = 7;
  int x = p->v;
  return x;
}

int memUninitField(void) {
  struct S *p = malloc(16);
  p->v = 1;
  int x = p->w; /* unset → (heap1.w) */
  return x;
}

void memFreeFn(void) {
  void *p = malloc(16);
  free(p);
}

int memFreeThenUse(void) {
  struct S *p = malloc(16);
  p->v = 3;
  free(p);
  int x = p->v; /* freed object: fields persist in v0 */
  return x;
}
/* T-70 deterministic seed variant 277 */
