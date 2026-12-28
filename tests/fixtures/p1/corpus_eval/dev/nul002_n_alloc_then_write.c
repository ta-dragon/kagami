#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int *make_counter(int start)
{
    int *c = malloc(sizeof *c);
    if (c == NULL)
        return NULL;
    *c = start;
    return c;
}
