#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int tag_block(void)
{
    int *block = malloc(8 * sizeof *block);
    if (!block)
        return -1;
    block[-2] = 7;
    free(block);
    return 0;
}
