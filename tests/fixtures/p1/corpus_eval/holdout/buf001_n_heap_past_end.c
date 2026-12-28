#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int heap_write(void)
{
    size_t n = 10;
    int *v = malloc(n * sizeof *v);
    if (!v)
        return -1;
    for (size_t i = 0; i < n; i++)
        v[i] = (int)(i & 1);
    int last = v[n - 1];
    free(v);
    return last;
}
