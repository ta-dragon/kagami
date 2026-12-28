typedef void (*handler)(int *);

static void on_open(int *s) { *s = 1; }
static void on_close(int *s) { *s = 0; }
static void on_reset(int *s) { *s = -1; }

const handler handlers[] = { on_open, on_close, on_reset };
