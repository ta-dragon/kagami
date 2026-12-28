#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

static int consume_block(int *blk)
{
    int v = blk[0];
    free(blk);
    return v;
}

int run(void)
{
    int *b = calloc(2, sizeof *b);
    if (!b)
        return -1;
    int v = consume_block(b);
    free(b);
    return v;
}
