#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int *build_table(int n)
{
    int *table;
    table = calloc((size_t)n, sizeof *table);
    if (table == NULL)
        return NULL;
    return table;
}
