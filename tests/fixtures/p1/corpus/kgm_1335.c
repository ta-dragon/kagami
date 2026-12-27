/* Fixture for T-37 (KGM-MEM-002 RESOURCE_LEAK). */
extern void *malloc(unsigned long);
extern void *fopen(const char *, const char *);
extern int open(const char *, int);
extern int close(int);
extern int fclose(void *);
extern void free(void *);

int rlFileBad(void) {
  void *f = fopen("a", "r");   /* line 10: never closed */
  int x = 1;
  (void)x;
  return 0;
}

int rlFileGood(void) {
  void *f = fopen("a", "r");
  int x = 1;
  (void)x;
  fclose(f);
  return 0;
}

int rlFdBad(void) {
  int fd = open("a", 0);   /* line 25: never closed */
  return 0;
}

int rlFdGood(void) {
  int fd = open("a", 0);
  close(fd);
  return 0;
}

int rlReassignBad(void) {
  void *f = fopen("a", "r");   /* line 36: leaks */
  f = fopen("b", "r");          /* line 37: closed below */
  fclose(f);
  return 0;
}

int rlAliasGood(void) {
  void *f = fopen("a", "r");
  void *g = f;     /* alias */
  fclose(g);        /* closed through the alias */
  return 0;
}

int rlBothBad(void) {
  void *p = malloc(4);        /* line 50: T-26 LEAK */
  void *f = fopen("a", "r");  /* line 51: T-37 RESOURCE_LEAK */
  free(p);
  return 0;
}
/* T-70 deterministic seed variant 335 */
