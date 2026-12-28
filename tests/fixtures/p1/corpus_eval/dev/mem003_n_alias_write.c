#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void alias_write(void)
{
    int *block = malloc(4 * sizeof *block);
    int *view;
    if (!block)
        return;
    view = block;
    view[1] = 5;
    free(block);
}
