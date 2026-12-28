#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int *make_counter(int start)
{
    int *c = malloc(sizeof *c);
    *c = start;
    return c;
}
