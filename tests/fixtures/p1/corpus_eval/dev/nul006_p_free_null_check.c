#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void release(char *p)
{
    free(p);
    p = NULL;
    if (p)
        free(p);
}
