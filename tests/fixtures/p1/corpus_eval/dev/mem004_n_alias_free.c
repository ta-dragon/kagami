#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void separate(void)
{
    char *first = malloc(10);
    char *second = malloc(10);
    free(second);
    free(first);
}
