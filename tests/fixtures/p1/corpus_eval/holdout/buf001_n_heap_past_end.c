#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int heap_write(void)
{
    int *v = malloc(16 * sizeof *v);
    if (!v)
        return -1;
    v[9] = 1;
    free(v);
    return 0;
}
