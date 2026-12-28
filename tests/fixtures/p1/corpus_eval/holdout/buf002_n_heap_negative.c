#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int tag_block(void)
{
    int *raw = malloc(9 * sizeof *raw);
    if (!raw)
        return -1;
    int *user = raw + 1;
    user[-1] = 7;
    free(raw);
    return 0;
}
