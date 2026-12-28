#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct ctx { char *scratch; };

static void ctx_clear(struct ctx *c)
{
    free(c->scratch);
    c->scratch = NULL;
}

void ctx_destroy(struct ctx *c)
{
    ctx_clear(c);
    free(c->scratch);
    free(c);
}
